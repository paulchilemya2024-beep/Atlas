#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>

int evaluate(const std::string& board, bool white) {
    int score = 0;
    for (int square = 0; square < 64; ++square) {
        const auto piece = static_cast<unsigned char>(board[square]);
        const int center = 14 - std::abs(2 * (square / 8) - 7)
                              - std::abs(2 * (square % 8) - 7);
        int value = 0;
        switch (std::tolower(piece)) {
            case 'p': value = 100 + center; break;
            case 'n': value = 320 + 4 * center; break;
            case 'b': value = 330 + 2 * center; break;
            case 'r': value = 500; break;
            case 'q': value = 900; break;
            default: continue;
        }
        score += (bool(std::islower(piece)) == white) ? value : -value;
    }
    return score;
}

int main() {
    int white, count;
    if (!(std::cin >> white >> count) || count < 1 || count > 256) return 1;
    int best = 0, bestScore = -1000000, bestReply = -1;
    for (int index = 0; index < count; ++index) {
        int replies, terminalScore;
        if (!(std::cin >> replies >> terminalScore) || replies < 0 || replies > 256) return 1;
        int score = replies ? 1000000 : terminalScore;
        int worstReply = -1;
        for (int reply = 0; reply < replies; ++reply) {
            std::string board;
            if (!(std::cin >> board) || board.size() != 64) return 1;
            const int replyScore = evaluate(board, white);
            if (replyScore < score) {
                score = replyScore;
                worstReply = reply;
            }
        }
        if (score > bestScore) {
            best = index;
            bestReply = worstReply;
            bestScore = score;
        }
    }
    std::cout << best << ' ' << bestScore << ' ' << bestReply << '\n';
}

