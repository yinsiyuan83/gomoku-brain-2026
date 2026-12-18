// brain.cpp —— 五子棋大脑程序
//
// 答辩按这个顺序讲：
//   1. 协议层：一行一条指令；只在收到 TURN 时输出坐标，其余输出全部走 DEBUG。
//   2. 评估：把棋盘切成「长度 5 的窗口」，窗口内只有自己人时按子数打分，
//      再按窗口两端是否空着给权重——这就是活四和死四的区别。
//   3. 搜索：alpha-beta + 迭代加深 + 置换表 + 着法排序；
//      遇到「冲四」不减深度，对手被强制只能堵那一个点——这是 VCF 的骨架。
//
// 坐标：(row, col)，左上 (0,0)，与 PDF 附录一致；协议输出按「行在前、列在后」。

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static const int N = 12;
static const int EMPTY = 0, BLACK = 1, WHITE = 2;

static int board[N][N];
static int me = BLACK, opp = WHITE;

// 四个方向：竖、横、右下斜、左下斜
static const int DR[4] = {1, 0, 1, 1};
static const int DC[4] = {0, 1, 1, -1};

static const int WIN_SCORE = 10000000;

// ---------- 候选点维护 ----------
// near_cnt[r][c]：以 (r,c) 为中心 5x5 内有多少颗棋子。
// 增量维护，落子/撤子时只改周围 25 格，不必每个节点重扫全盘。
static int8_t near_cnt[N][N];

static inline void mark_near(int r, int c, int delta) {
    for (int dr = -2; dr <= 2; ++dr)
        for (int dc = -2; dc <= 2; ++dc) {
            int nr = r + dr, nc = c + dc;
            if (nr >= 0 && nr < N && nc >= 0 && nc < N) near_cnt[nr][nc] += (int8_t)delta;
        }
}

static void rebuild_near() {
    std::memset(near_cnt, 0, sizeof near_cnt);
    for (int r = 0; r < N; ++r)
        for (int c = 0; c < N; ++c)
            if (board[r][c] != EMPTY) mark_near(r, c, 1);
}

// ---------- 计时 ----------
using Clock = std::chrono::steady_clock;
static Clock::time_point t_start;
static double time_budget = 1.75;     // 单步预算；平台限制 2 秒，留 0.25 秒余量
static double hard_deadline = 1.85;   // 硬保险：无论如何不越过
static bool timeup = false;
static long long nodes = 0;
static double time_used = 0;          // 我方本局累计用时；用于把总时间压在 90 秒以内
static int last_depth = 0;            // 上一次完整搜完的层数（只用于调试输出）
static char last_reason = 's';        // 这一手是怎么来的：w=直接成五 f=强制堵点 v=VCF s=搜索

static double elapsed() {
    return std::chrono::duration<double>(Clock::now() - t_start).count();
}

// ---------- Zobrist 与置换表 ----------
static uint64_t Z[N][N][3];
static uint64_t cur_hash = 0;

static uint64_t splitmix64(uint64_t &x) {
    x += 0x9E3779B97F4A7C15ULL;
    uint64_t z = x;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

struct TTEntry {
    uint64_t key;
    int32_t score;
    int16_t depth;
    uint8_t flag;      // 0 精确，1 下界，2 上界
    int8_t move;       // r*12+c，-1 表示无
};

static const int TT_BITS = 20;
static std::vector<TTEntry> tt;

static void tt_init() {
    tt.assign(1u << TT_BITS, TTEntry{0, 0, -1, 0, -1});
    uint64_t seed = 20261130ULL;
    for (int r = 0; r < N; ++r)
        for (int c = 0; c < N; ++c)
            for (int k = 0; k < 3; ++k) Z[r][c][k] = splitmix64(seed);
}

static inline TTEntry &tt_slot(uint64_t key) {
    return tt[key & ((1u << TT_BITS) - 1)];
}

// ---------- 胜负判定 ----------
static bool has_five(int r, int c, int color) {
    for (int d = 0; d < 4; ++d) {
        int cnt = 1;
        for (int s = 1; s <= 4; ++s) {
            int nr = r + s * DR[d], nc = c + s * DC[d];
            if (nr < 0 || nr >= N || nc < 0 || nc >= N || board[nr][nc] != color) break;
            ++cnt;
        }
        for (int s = 1; s <= 4; ++s) {
            int nr = r - s * DR[d], nc = c - s * DC[d];
            if (nr < 0 || nr >= N || nc < 0 || nc >= N || board[nr][nc] != color) break;
            ++cnt;
        }
        if (cnt >= 5) return true;
    }
    return false;
}

// ---------- 形状识别（用于着法排序与威胁判断）----------
// 假设在 (r,c) 落 color 的子：某一方向上形成多少连子、两端还空几个。
static inline void dir_shape(int r, int c, int dr, int dc, int color, int &cnt, int &opens) {
    cnt = 1;
    opens = 0;
    int nr = r + dr, nc = c + dc;
    while (nr >= 0 && nr < N && nc >= 0 && nc < N && board[nr][nc] == color) { ++cnt; nr += dr; nc += dc; }
    if (nr >= 0 && nr < N && nc >= 0 && nc < N && board[nr][nc] == EMPTY) ++opens;
    int pr = r - dr, pc = c - dc;
    while (pr >= 0 && pr < N && pc >= 0 && pc < N && board[pr][pc] == color) { ++cnt; pr -= dr; pc -= dc; }
    if (pr >= 0 && pr < N && pc >= 0 && pc < N && board[pr][pc] == EMPTY) ++opens;
}

static inline int shape_value(int cnt, int opens) {
    if (cnt >= 5) return 100000;
    if (cnt == 4) return opens >= 2 ? 20000 : (opens == 1 ? 3000 : 0);
    if (cnt == 3) return opens >= 2 ? 1500 : (opens == 1 ? 200 : 0);
    if (cnt == 2) return opens >= 2 ? 100 : (opens == 1 ? 20 : 0);
    if (cnt == 1) return opens >= 2 ? 5 : 1;
    return 0;
}

// 一个空位对 color 的威胁值：四个方向之和，两条以上强威胁再放大。
static int cell_threat(int r, int c, int color) {
    int total = 0, strong = 0;
    for (int d = 0; d < 4; ++d) {
        int cnt, opens;
        dir_shape(r, c, DR[d], DC[d], color, cnt, opens);
        int v = shape_value(cnt, opens);
        total += v;
        if (v >= 1500) ++strong;
    }
    if (strong >= 2) total += total / 2;
    return total;
}

// 落子之后这一手在四方向上的威胁：
//   9 —— 已经成五；
//   1/2 —— 形成了几个「四」的完成点（对手必须去堵的点）；
//   0 —— 没有立即威胁。
static int four_after(int r, int c, int color, int pts[2][2]) {
    int n = 0;
    for (int d = 0; d < 4; ++d) {
        int cnt = 1, ends = 0, er[2], ec[2];
        int nr = r + DR[d], nc = c + DC[d];
        while (nr >= 0 && nr < N && nc >= 0 && nc < N && board[nr][nc] == color) {
            ++cnt; nr += DR[d]; nc += DC[d];
        }
        if (nr >= 0 && nr < N && nc >= 0 && nc < N && board[nr][nc] == EMPTY) {
            er[ends] = nr; ec[ends] = nc; ++ends;
        }
        int pr = r - DR[d], pc = c - DC[d];
        while (pr >= 0 && pr < N && pc >= 0 && pc < N && board[pr][pc] == color) {
            ++cnt; pr -= DR[d]; pc -= DC[d];
        }
        if (pr >= 0 && pr < N && pc >= 0 && pc < N && board[pr][pc] == EMPTY) {
            er[ends] = pr; ec[ends] = pc; ++ends;
        }
        if (cnt >= 5) return 9;
        if (cnt == 4) {
            for (int k = 0; k < ends && n < 2; ++k) { pts[n][0] = er[k]; pts[n][1] = ec[k]; ++n; }
        }
    }
    return n;
}

// ---------- 评估 ----------
// 窗口法：所有长度为 5 的窗口，窗口内只有一种颜色时按子数打分，
// 再乘上窗口两端的开放度——活四和死四的区别就在这里。
//
// 增量维护：一步棋只影响经过它的 4 条线（一行、一列、两条斜线），
// 其余 66 条线的分数根本没变，所以不必每个节点都重扫全盘。
static const int WSCORE[6] = {0, 2, 30, 600, 20000, WIN_SCORE};
static long long g_line[4][23];
static long long g_eval = 0;

static inline int line_id_of(int d, int r, int c) {
    switch (d) {
        case 0:  return c;             // 竖线：列号
        case 1:  return r;             // 横线：行号
        case 2:  return r - c + 11;    // 右下斜
        default: return r + c;         // 左下斜
    }
}

// 枚举一条线上的所有格子，返回格子数
static int line_cells(int d, int id, int cells[12][2]) {
    int n = 0;
    if (d == 0) {
        for (int r = 0; r < N; ++r) { cells[n][0] = r; cells[n][1] = id; ++n; }
    } else if (d == 1) {
        for (int c = 0; c < N; ++c) { cells[n][0] = id; cells[n][1] = c; ++n; }
    } else if (d == 2) {
        int k = id - 11;
        int r = k > 0 ? k : 0, c = k > 0 ? 0 : -k;
        while (r < N && c < N) { cells[n][0] = r; cells[n][1] = c; ++n; ++r; ++c; }
    } else {
        int r = id < N ? 0 : id - (N - 1);
        int c = id < N ? id : N - 1;
        while (r < N && c >= 0) { cells[n][0] = r; cells[n][1] = c; ++n; ++r; --c; }
    }
    return n;
}

static long long line_score(int d, int id) {
    int cells[12][2];
    int n = line_cells(d, id, cells);
    if (n < 5) return 0;
    long long total = 0;
    for (int i = 0; i + 5 <= n; ++i) {
        int mine = 0, theirs = 0;
        for (int k = 0; k < 5; ++k) {
            int v = board[cells[i + k][0]][cells[i + k][1]];
            if (v == me) ++mine;
            else if (v == opp) ++theirs;
        }
        if (mine && theirs) continue;
        int open = 0;
        if (i > 0 && board[cells[i - 1][0]][cells[i - 1][1]] == EMPTY) ++open;
        if (i + 5 < n && board[cells[i + 5][0]][cells[i + 5][1]] == EMPTY) ++open;
        int f = open + 1;                        // 1=两头堵死，2=一头空，3=两头都空
        if (theirs) total -= (long long)WSCORE[theirs] * f * 11 / 20;
        else total += (long long)WSCORE[mine] * f / 2;
    }
    return total;
}

static void eval_rebuild() {
    g_eval = 0;
    for (int d = 0; d < 4; ++d) {
        int lim = (d < 2) ? 12 : 23;
        for (int id = 0; id < lim; ++id) {
            g_line[d][id] = line_score(d, id);
            g_eval += g_line[d][id];
        }
    }
}

// 棋盘上 (r,c) 这一格变了以后，只重算经过它的 4 条线
static inline void eval_touch(int r, int c) {
    for (int d = 0; d < 4; ++d) {
        int id = line_id_of(d, r, c);
        g_eval -= g_line[d][id];
        g_line[d][id] = line_score(d, id);
        g_eval += g_line[d][id];
    }
}

static int evaluate() {
#ifdef EVAL_STUB
    return 0;   // 只用于测量：评估函数占了多少时间（不参与对局）
#else
    long long v = g_eval;
    const long long cap = WIN_SCORE / 2;
    if (v > cap) v = cap;
    if (v < -cap) v = -cap;
    return (int)v;
#endif
}

// ---------- 落子 / 撤子的统一入口 ----------
// 棋盘、哈希、候选点计数、评估值四样东西必须同时改，统一从这里走，避免漏掉某一样。
static inline void put_stone(int r, int c, int color) {
    board[r][c] = color;
    cur_hash ^= Z[r][c][color];
    mark_near(r, c, 1);
    eval_touch(r, c);
}

static inline void take_stone(int r, int c, int color) {
    board[r][c] = EMPTY;
    cur_hash ^= Z[r][c][color];
    mark_near(r, c, -1);
    eval_touch(r, c);
}

#ifdef ENGINE_TEST
// 自检：把 70 条线全部重算一遍，和增量维护的结果对比。只在不一致时往 stderr 说话。
static void eval_check() {
    long long s = 0;
    for (int d = 0; d < 4; ++d) {
        int lim = (d < 2) ? 12 : 23;
        for (int id = 0; id < lim; ++id) {
            long long v = line_score(d, id);
            if (v != g_line[d][id])
                std::fprintf(stderr, "LINE DRIFT d=%d id=%d cached=%lld real=%lld\n",
                             d, id, g_line[d][id], v);
            s += v;
        }
    }
    if (s != g_eval) std::fprintf(stderr, "EVAL DRIFT cached=%lld real=%lld\n", g_eval, s);
}
#endif

// ---------- 着法生成与排序 ----------
// 只考虑已有棋子周围两格内的空位：五子棋的战场永远贴着棋子。
// 用调用方给的定长数组，避免每个节点都动态分配。
static int gen_moves(int *out) {
    int n = 0;
    for (int r = 0; r < N; ++r)
        for (int c = 0; c < N; ++c)
            if (board[r][c] == EMPTY && near_cnt[r][c] > 0) out[n++] = r * N + c;
    return n;
}

// 便宜的邻域分：只看周围 8 格，用于深处节点（深处的节点数最多，排序不值得花大价钱）。
static inline int cheap_score(int r, int c, int side) {
    int s = 0;
    for (int dr = -1; dr <= 1; ++dr)
        for (int dc = -1; dc <= 1; ++dc) {
            if (!dr && !dc) continue;
            int nr = r + dr, nc = c + dc;
            if (nr < 0 || nr >= N || nc < 0 || nc >= N) continue;
            if (board[nr][nc] == side) s += 3;
            else if (board[nr][nc] == 3 - side) s += 2;
        }
    return s;
}

// 只挑出前 k 个最好的（k 就是宽度上限），不必把几十个候选全排序。
// 全排序是插入排序 O(n²)，这里只做 k 轮选择，O(k·n)——节点内最贵的一步。
static void order_moves(int *mv, int n, int depth, int k, int side) {
    int sc[144];
    for (int i = 0; i < n; ++i) {
        int r = mv[i] / N, c = mv[i] % N;
        sc[i] = (depth >= 4) ? cell_threat(r, c, side) * 2 + cell_threat(r, c, 3 - side)
                             : cheap_score(r, c, side);
    }
    int top = (k < n) ? k : n;
    for (int i = 0; i < top; ++i) {
        int bi = i;
        for (int j = i + 1; j < n; ++j)
            if (sc[j] > sc[bi]) bi = j;
        if (bi != i) { std::swap(mv[i], mv[bi]); std::swap(sc[i], sc[bi]); }
    }
}

// ---------- 搜索 ----------
// br/bc >= 0 表示：上一步对手形成了冲四，本节点只能堵这个点。
static int negamax(int depth, int alpha, int beta, int side, int br = -1, int bc = -1) {
    if (timeup) return 0;
    if ((++nodes & 511) == 0 && elapsed() > time_budget) { timeup = true; return 0; }

    TTEntry &e = tt_slot(cur_hash);
    int tt_move = -1;
    if (br < 0 && e.key == cur_hash) {   // 被逼堵的节点着法集合不同，不能复用置换表
        tt_move = e.move;
        if (e.depth >= depth) {
            if (e.flag == 0) return e.score;
            if (e.flag == 1 && e.score >= beta) return e.score;
            if (e.flag == 2 && e.score <= alpha) return e.score;
        }
    }
    if (depth <= 0 && br < 0) return (side == me) ? evaluate() : -evaluate();
    if (depth <= -8) return (side == me) ? evaluate() : -evaluate();

    int mv[144];
    int nm = 0;
    if (br >= 0 && board[br][bc] == EMPTY) {
        // 被对手的冲四逼着堵——但前提是自己没有立刻成五的点：
        // 有的话直接成五赢，根本不用理会他的四。
        // （漏了这一步，搜索会把「对手堵四后自己形成活四」误判成必胜。）
        int tmp[144];
        int nt = gen_moves(tmp);
        for (int i = 0; i < nt; ++i) {
            int r = tmp[i] / N, c = tmp[i] % N;
            board[r][c] = side;
            bool w = has_five(r, c, side);
            board[r][c] = EMPTY;
            if (w) return WIN_SCORE - (int)(20 - depth);
        }
        mv[nm++] = br * N + bc;
    } else {
        nm = gen_moves(mv);
        if (nm == 0) return 0;
        // 限宽：只搜排在最前的若干着法，用宽度换深度。
        int width = (depth >= 5) ? 14 : 10;
        order_moves(mv, nm, depth, width, side);
        if (nm > width) nm = width;
        if (tt_move >= 0) {
            int pos = -1;
            for (int i = 0; i < nm; ++i) if (mv[i] == tt_move) { pos = i; break; }
            if (pos < 0 && nm > 0) { mv[nm - 1] = tt_move; pos = nm - 1; }  // 不在前宽内就挤掉最弱的一个
            if (pos > 0) std::swap(mv[0], mv[pos]);
        }
    }

    int best = -WIN_SCORE * 2, best_move = -1;
    int alpha0 = alpha;
    for (int i = 0; i < nm; ++i) {
        int m = mv[i];
        int r = m / N, c = m % N;
        put_stone(r, c, side);

        int pts[2][2];
        int nb = four_after(r, c, side, pts);
        int val;
        if (nb == 9) {
            val = WIN_SCORE - (int)(20 - depth);          // 成五
        } else if (nb >= 1) {
            // 冲四/双四：对手只能堵 pts[0]，延伸一层继续追这条强制线。
            // 双四不直接判胜，让搜索自己在下一步看到「堵了一个还有一个」。
            int nd = (depth > 0) ? depth : depth - 1;
            val = -negamax(nd, -beta, -alpha, 3 - side, pts[0][0], pts[0][1]);
        } else {
            val = -negamax(depth - 1, -beta, -alpha, 3 - side);
        }

        take_stone(r, c, side);
        if (timeup) return 0;
        if (val > best) { best = val; best_move = m; }
        if (val > alpha) alpha = val;
        if (alpha >= beta) break;      // ← β 剪枝：对手不会走进这个分支
    }

    if (br < 0) {
        TTEntry &ne = tt_slot(cur_hash);
        ne.key = cur_hash;
        ne.score = best;
        ne.depth = (int16_t)depth;
        ne.flag = (best <= alpha0) ? 2 : (best >= beta ? 1 : 0);
        ne.move = (int8_t)best_move;
    }
    return best;
}

// ---------- VCF：连续冲四的强制胜 ----------
// 思路：只考虑「冲四」这一种着法。对手唯一的选择是堵那一个点，于是一路强制下去。
// 只要这条链能走到五连，就是必胜。它比 alpha-beta 看得远得多，因为它砍掉了所有不相关的变化。
static long long vcf_nodes = 0;
static const long long VCF_LIMIT = 80000;

static bool vcf_win(int side, int depth) {
    if (depth <= 0) return false;
    if (++vcf_nodes > VCF_LIMIT) return false;
    if ((vcf_nodes & 255) == 0 && elapsed() > time_budget) return false;

    int cand[144];
    int ncand = gen_moves(cand);

    // 1) 能直接成五，直接赢
    for (int i = 0; i < ncand; ++i) {
        int m = cand[i];
        int r = m / N, c = m % N;
        board[r][c] = side;
        bool w = has_five(r, c, side);
        board[r][c] = EMPTY;
        if (w) return true;
    }
    // 2) 逐个冲四：对手被迫堵唯一那个点，下一手仍然轮到我方
    //    但前提是「对手没有自己的先手五」——否则他根本不会来堵，直接成五赢。
    for (int i = 0; i < ncand; ++i) {
        int m = cand[i];
        int r = m / N, c = m % N;
        if (board[r][c] != EMPTY) continue;
        board[r][c] = side;
        mark_near(r, c, 1);
        int pts[2][2];
        int nb = four_after(r, c, side, pts);
        bool win = false;
        if (nb >= 2) {
            // 「双四/活四」也要先确认对手不能立即成五——否则他根本不会来堵。
            bool they = false;
            for (int j = 0; j < ncand; ++j) {
                int xr = cand[j] / N, xc = cand[j] % N;
                if (board[xr][xc] != EMPTY) continue;
                board[xr][xc] = 3 - side;
                they = has_five(xr, xc, 3 - side);
                board[xr][xc] = EMPTY;
                if (they) break;
            }
            win = !they;
        } else if (nb == 1 && board[pts[0][0]][pts[0][1]] == EMPTY) {
            int br = pts[0][0], bc = pts[0][1];
            board[br][bc] = 3 - side;
            mark_near(br, bc, 1);
            // 关键前提：对手此刻若能直接成五，我们的「四」不算先手，整条线作废
            bool they_win_now = false;
            for (int j = 0; j < ncand; ++j) {
                int xr = cand[j] / N, xc = cand[j] % N;
                if (board[xr][xc] != EMPTY) continue;
                board[xr][xc] = 3 - side;
                they_win_now = has_five(xr, xc, 3 - side);
                board[xr][xc] = EMPTY;
                if (they_win_now) break;
            }
            if (!they_win_now) win = vcf_win(side, depth - 1);
            mark_near(br, bc, -1);
            board[br][bc] = EMPTY;
        }
        mark_near(r, c, -1);
        board[r][c] = EMPTY;
        if (win) return true;
        if (vcf_nodes > VCF_LIMIT) return false;
    }
    return false;
}

// 根节点：找一个能靠连续冲四取胜的首着；没有就返回 -1。
static int vcf_root_move() {
    vcf_nodes = 0;
    int cand[144];
    int ncand = gen_moves(cand);
    for (int i = 0; i < ncand; ++i) {
        int m = cand[i];
        int r = m / N, c = m % N;
        board[r][c] = me;
        mark_near(r, c, 1);
        int pts[2][2];
        int nb = four_after(r, c, me, pts);
        bool win = false;
        if (nb == 9 || nb >= 2) {
            win = true;
        } else if (nb == 1 && board[pts[0][0]][pts[0][1]] == EMPTY) {
            int br = pts[0][0], bc = pts[0][1];
            board[br][bc] = opp;
            mark_near(br, bc, 1);
            win = vcf_win(me, 12);
            mark_near(br, bc, -1);
            board[br][bc] = EMPTY;
        }
        mark_near(r, c, -1);
        board[r][c] = EMPTY;
        if (win) return m;
        if (elapsed() > time_budget * 0.45) return -1;   // VCF 最多吃掉四成预算
    }
    return -1;
}

// ---------- 选点 ----------
static int choose_move() {
    int moves[144];
    int nmoves = gen_moves(moves);
    if (nmoves == 0) {
        for (int r = 0; r < N; ++r)
            for (int c = 0; c < N; ++c)
                if (board[r][c] == EMPTY) return r * N + c;
        return -1;
    }

    // 一步必胜：直接下
    for (int i = 0; i < nmoves; ++i) {
        int m = moves[i];
        int r = m / N, c = m % N;
        board[r][c] = me;
        bool w = has_five(r, c, me);
        board[r][c] = EMPTY;
        if (w) { last_reason = 'w'; return m; }
    }
    // 对手一步必胜：能堵就堵，只有一个点时直接堵
    std::vector<int> forced;
    for (int i = 0; i < nmoves; ++i) {
        int m = moves[i];
        int r = m / N, c = m % N;
        board[r][c] = opp;
        bool w = has_five(r, c, opp);
        board[r][c] = EMPTY;
        if (w) forced.push_back(m);
    }
#ifdef ENGINE_TEST
    std::printf("DEBUG cands=%d forced=%d\n", nmoves, (int)forced.size());
    for (size_t i = 0; i < forced.size(); ++i)
        std::printf("DEBUG   forced at %d %d\n", forced[i] / N, forced[i] % N);
    std::fflush(stdout);
#endif
    if (forced.size() == 1) { last_reason = 'f'; return forced[0]; }

    // 先问一句：我有没有「连续冲四」的必胜链？有就直接走，不必再搜。
    int vcfm = vcf_root_move();
    if (vcfm >= 0) { last_reason = 'v'; return vcfm; }

    order_moves(moves, nmoves, 6, nmoves, me);   // 根节点全排序：剪枝效率几乎完全取决于前面的着法好不好

    int best_move = moves[0];
    last_depth = 0;
    for (int depth = 2; depth <= 12; ++depth) {
        if (elapsed() > hard_deadline) break;
        nodes = 0;
        timeup = false;
        int alpha = -WIN_SCORE * 2, beta = WIN_SCORE * 2;
        int best = -WIN_SCORE * 2, best_here = -1;
        for (int i = 0; i < nmoves; ++i) {
            int m = moves[i];
            int r = m / N, c = m % N;
            put_stone(r, c, me);
            int pts[2][2];
            int nb = four_after(r, c, me, pts);
            int val;
            if (nb == 9) {
                val = WIN_SCORE;
            } else if (nb >= 1) {
                val = -negamax(depth, -beta, -alpha, opp, pts[0][0], pts[0][1]);
            } else {
                val = -negamax(depth - 1, -beta, -alpha, opp);
            }
            take_stone(r, c, me);
            if (timeup) break;
#ifdef ENGINE_TEST
            if (std::getenv("BRAIN_VERBOSE"))
                std::fprintf(stderr, "  depth %d move %d,%d val %d\n", depth, r, c, val);
#endif
            if (val > best) { best = val; best_here = m; }
            if (val > alpha) alpha = val;
        }
        if (timeup) break;                 // 本层没搜完，沿用上一层的结论
        if (best_here >= 0) best_move = best_here;
        last_depth = depth;
        if (best >= WIN_SCORE - 100) break;   // 已经算到必胜，不必再深
    }
    return best_move;
}

// ---------- 协议层 ----------
static void setup_initial() {
    // PDF 附录：初始正中 2x2 —— 黑 (5,6)(6,5)，白 (5,5)(6,6)
    board[5][6] = BLACK; board[6][5] = BLACK;
    board[5][5] = WHITE; board[6][6] = WHITE;
}

int main() {
    setup_initial();
    rebuild_near();
    tt_init();
    for (int r = 0; r < N; ++r)
        for (int c = 0; c < N; ++c)
            if (board[r][c] != EMPTY) cur_hash ^= Z[r][c][board[r][c]];
    eval_rebuild();

    char line[512];
    while (std::fgets(line, sizeof line, stdin)) {
        if (std::strncmp(line, "START", 5) == 0) {
            me = std::atoi(line + 5);
            opp = 3 - me;
            eval_rebuild();          // 评估是「从我方视角」算的，颜色定了才能算
            std::printf("OK\n");
            std::fflush(stdout);
        } else if (std::strncmp(line, "PLACE", 5) == 0) {
            int x = -1, y = -1;
            if (std::sscanf(line + 5, "%d %d", &x, &y) == 2 &&
                x >= 0 && x < N && y >= 0 && y < N && board[x][y] == EMPTY) {
                put_stone(x, y, opp);
            }
        } else if (std::strncmp(line, "TURN", 4) == 0) {
            t_start = Clock::now();
            nodes = 0;
            timeup = false;
            // 总时间自适应：全局上限 90 秒，按「还剩多少」分摊到后面每一手。
            // 短局用满 1.6 秒，长局自动收窄，避免下到一百多手时被总时间判负。
            double per = (85.0 - time_used) / 24.0;
            if (per > 1.75) per = 1.75;
            if (per < 0.20) per = 0.20;
            time_budget = per;
            hard_deadline = per + 0.10;
#ifdef ENGINE_TEST
            eval_check();
#endif
            int m = choose_move();
            if (m < 0) { std::printf("0 0\n"); std::fflush(stdout); continue; }
            int r = m / N, c = m % N;
            put_stone(r, c, me);
            // DEBUG 放在走子之前：平台只把「等待应答期间」到达的调试行收进日志。
            std::printf("DEBUG t=%.2f d=%d n=%lld %c\n", elapsed(), last_depth, nodes, last_reason);
            std::fflush(stdout);
            time_used += elapsed();
            std::printf("%d %d\n", r, c);
            std::fflush(stdout);
#ifdef ENGINE_TEST
        } else if (std::strncmp(line, "FORCE", 5) == 0) {
            // 只在测试编译（-DENGINE_TEST）时存在：把某一手直接摆上棋盘，用来重放平台棋谱。
            int x = -1, y = -1;
            if (std::sscanf(line + 5, "%d %d", &x, &y) == 2 &&
                x >= 0 && x < N && y >= 0 && y < N && board[x][y] == EMPTY) {
                put_stone(x, y, me);
            }
#endif
        } else if (std::strncmp(line, "END", 3) == 0) {
            break;
        }
    }
    return 0;
}
