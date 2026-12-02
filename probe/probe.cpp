// probe.cpp — 探针程序（第一次提交用）
// 目的：用一次真实对局换取平台的完整日志，验证协议、坐标约定与计时。
// 行为：收到 START 回 OK；收到 TURN 落第一个空位；其余指令只更新棋盘。
// 坐标约定：X = 行（0 在上），Y = 列（0 在左）。若此约定与平台不符，日志里会出现非法落子。
#include <cstdio>
#include <cstring>
#include <cstdlib>

static int board[12][12];   // 0 空，1 黑，2 白
static int myColor = 1;

int main() {
    // 初始正中 2x2：黑 (5,6)(6,5)，白 (5,5)(6,6)
    board[5][6] = 1; board[6][5] = 1;
    board[5][5] = 2; board[6][6] = 2;

    char line[512];
    while (std::fgets(line, sizeof line, stdin)) {
        if (std::strncmp(line, "START", 5) == 0) {
            myColor = std::atoi(line + 5);
            std::printf("OK\n");
            std::fflush(stdout);
            std::printf("DEBUG probe: start color=%d\n", myColor);
            std::fflush(stdout);
        } else if (std::strncmp(line, "PLACE", 5) == 0) {
            int x = 0, y = 0;
            if (std::sscanf(line + 5, "%d %d", &x, &y) == 2 && x >= 0 && x < 12 && y >= 0 && y < 12)
                board[x][y] = 3 - myColor;
            std::printf("DEBUG probe: place %d %d\n", x, y);
            std::fflush(stdout);
        } else if (std::strncmp(line, "TURN", 4) == 0) {
            int px = -1, py = -1;
            for (int x = 0; x < 12 && px < 0; ++x)
                for (int y = 0; y < 12; ++y)
                    if (!board[x][y]) { px = x; py = y; break; }
            if (px < 0) { px = 0; py = 0; }   // 满盘兜底：平台已判定和局，不会真的用到
            board[px][py] = myColor;
            std::printf("%d %d\n", px, py);
            std::fflush(stdout);
            std::printf("DEBUG probe: turn -> %d %d\n", px, py);
            std::fflush(stdout);
        } else if (std::strncmp(line, "END", 3) == 0) {
            std::printf("DEBUG probe: end %s", line + 3);
            std::fflush(stdout);
            break;
        }
    }
    return 0;
}
