// Atlas chess coach engine.
//
// A self-contained alpha-beta search engine. It owns the chess rules: board
// model, move generation (including castling, en passant and under-promotion),
// make-move, legality filtering, a material + piece-square-table evaluation,
// quiescence search and iterative deepening under a wall-clock budget.
//
// Board encoding (shared with the Atlas browser client so the two never
// disagree about legality):
//   - 64 characters, index 0 = a8 and index 63 = h1 (row 0 is rank 8).
//   - lowercase letter  = White piece   (pnbrqk)
//   - uppercase letter  = Black piece   (PNBRQK)
//   - '.'               = empty square
//
// Protocol
//   stdin : <board64> <side> <castling> <ep> <depth>
//       board64   64 chars as above
//       side      'w' (White, the lowercase side) or 'b' (Black) to move
//       castling  comma-separated home-square indices that still hold a right
//                 (king + rook start squares: 4,0,7 for Black; 60,56,63 for
//                 White), or '-' for none
//       ep        en-passant target square index, or '-' for none
//       depth     maximum search depth in plies (clamped to 1..6)
//   stdout: <from> <to> <promo> <score> <replyFrom> <replyTo>
//       from/to       best move squares, or -1 -1 if the side to move is mated
//                     or stalemated
//       promo         promotion piece (lowercase q/r/b/n) or '-'
//       score         centipawns from the moving side's perspective
//       replyFrom/To  the opponent's best reply squares, or -1 -1 if none
//
// Build: c++ -std=c++17 -O2 coach.cpp -o coach

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kMate = 1'000'000;      // score for being checkmated (ply 0)
constexpr int kInfinity = 2'000'000;  // alpha/beta bound
constexpr int kMaxDepth = 6;          // hard ceiling on search depth
constexpr int kQuiesceCap = 8;        // extra plies allowed in quiescence

// ---------------------------------------------------------------------------
// Board geometry. Row 0 is rank 8, column 0 is file a.
// ---------------------------------------------------------------------------
inline int row(int sq) { return sq >> 3; }
inline int col(int sq) { return sq & 7; }
inline bool onBoard(int r, int c) { return r >= 0 && r < 8 && c >= 0 && c < 8; }

inline bool isWhite(char p) { return p != '.' && std::islower(static_cast<unsigned char>(p)); }
inline bool isOwn(char p, bool white) { return p != '.' && isWhite(p) == white; }
inline bool isEnemy(char p, bool white) { return p != '.' && isWhite(p) != white; }
inline char lower(char p) { return static_cast<char>(std::tolower(static_cast<unsigned char>(p))); }

// ---------------------------------------------------------------------------
// Position: the full game state passed by value through the search tree. The
// state is small (~80 bytes), so copying at each node keeps make-move simple
// and bug-free.
// ---------------------------------------------------------------------------
struct Position {
    std::array<char, 64> board{};
    bool whiteToMove = true;
    std::array<bool, 64> castle{};  // right still held at this home square
    int ep = -1;                    // en-passant target square, or -1
};

struct Move {
    int from = -1;
    int to = -1;
    char promo = '.';  // promotion piece in White's (lowercase) case, or '.'
};

int pieceValue(char p) {
    switch (lower(p)) {
        case 'p': return 100;
        case 'n': return 320;
        case 'b': return 330;
        case 'r': return 500;
        case 'q': return 900;
        default:  return 0;  // king not counted in material
    }
}

// ---------------------------------------------------------------------------
// Piece-square tables (Michniewski "simplified evaluation"), indexed a1 = 0.
// ---------------------------------------------------------------------------
constexpr int kPawn[64] = {
      0,  0,  0,  0,  0,  0,  0,  0,
      5, 10, 10,-20,-20, 10, 10,  5,
      5, -5,-10,  0,  0,-10, -5,  5,
      0,  0,  0, 20, 20,  0,  0,  0,
      5,  5, 10, 25, 25, 10,  5,  5,
     10, 10, 20, 30, 30, 20, 10, 10,
     50, 50, 50, 50, 50, 50, 50, 50,
      0,  0,  0,  0,  0,  0,  0,  0,
};
constexpr int kKnight[64] = {
    -50,-40,-30,-30,-30,-30,-40,-50,
    -40,-20,  0,  0,  0,  0,-20,-40,
    -30,  0, 10, 15, 15, 10,  0,-30,
    -30,  5, 15, 20, 20, 15,  5,-30,
    -30,  0, 15, 20, 20, 15,  0,-30,
    -30,  5, 10, 15, 15, 10,  5,-30,
    -40,-20,  0,  5,  5,  0,-20,-40,
    -50,-40,-30,-30,-30,-30,-40,-50,
};
constexpr int kBishop[64] = {
    -20,-10,-10,-10,-10,-10,-10,-20,
    -10,  5,  0,  0,  0,  0,  5,-10,
    -10, 10, 10, 10, 10, 10, 10,-10,
    -10,  0, 10, 10, 10, 10,  0,-10,
    -10,  5,  5, 10, 10,  5,  5,-10,
    -10,  0,  5, 10, 10,  5,  0,-10,
    -10,  0,  0,  0,  0,  0,  0,-10,
    -20,-10,-10,-10,-10,-10,-10,-20,
};
constexpr int kRook[64] = {
      0,  0,  0,  5,  5,  0,  0,  0,
     -5,  0,  0,  0,  0,  0,  0, -5,
     -5,  0,  0,  0,  0,  0,  0, -5,
     -5,  0,  0,  0,  0,  0,  0, -5,
     -5,  0,  0,  0,  0,  0,  0, -5,
     -5,  0,  0,  0,  0,  0,  0, -5,
      5, 10, 10, 10, 10, 10, 10,  5,
      0,  0,  0,  0,  0,  0,  0,  0,
};
constexpr int kQueen[64] = {
    -20,-10,-10, -5, -5,-10,-10,-20,
    -10,  0,  0,  0,  0,  0,  0,-10,
    -10,  0,  5,  5,  5,  5,  0,-10,
     -5,  0,  5,  5,  5,  5,  0, -5,
      0,  0,  5,  5,  5,  5,  0, -5,
    -10,  5,  5,  5,  5,  5,  0,-10,
    -10,  0,  5,  0,  0,  0,  0,-10,
    -20,-10,-10, -5, -5,-10,-10,-20,
};
constexpr int kKing[64] = {
     20, 30, 10,  0,  0, 10, 30, 20,
     20, 20,  0,  0,  0,  0, 20, 20,
    -10,-20,-20,-20,-20,-20,-20,-10,
    -20,-30,-30,-40,-40,-30,-30,-20,
    -30,-40,-40,-50,-50,-40,-40,-30,
    -30,-40,-40,-50,-50,-40,-40,-30,
    -30,-40,-40,-50,-50,-40,-40,-30,
    -30,-40,-40,-50,-50,-40,-40,-30,
};

const int* pieceTable(char p) {
    switch (lower(p)) {
        case 'p': return kPawn;
        case 'n': return kKnight;
        case 'b': return kBishop;
        case 'r': return kRook;
        case 'q': return kQueen;
        case 'k': return kKing;
        default:  return nullptr;
    }
}

// Our index (a8 = 0) to standard table index (a1 = 0).
inline int toTableIndex(int sq) { return (7 - row(sq)) * 8 + col(sq); }

// Static evaluation, positive = good for White.
int evaluate(const Position& pos) {
    int score = 0;
    for (int sq = 0; sq < 64; ++sq) {
        char p = pos.board[sq];
        if (p == '.') continue;
        const int* table = pieceTable(p);
        bool white = isWhite(p);
        int ti = white ? toTableIndex(sq) : (toTableIndex(sq) ^ 56);
        int v = pieceValue(p) + (table ? table[ti] : 0);
        score += white ? v : -v;
    }
    return score;
}

// ---------------------------------------------------------------------------
// Attack detection: is `target` attacked by a piece of colour `byWhite`?
// ---------------------------------------------------------------------------
bool attacked(const Position& pos, int target, bool byWhite) {
    int tr = row(target), tc = col(target);
    const auto& b = pos.board;

    // Pawns. A White pawn advances toward smaller indices, so a White pawn that
    // attacks `target` sits one rank below it (larger index).
    char pawn = byWhite ? 'p' : 'P';
    int pr = byWhite ? tr + 1 : tr - 1;
    if (pr >= 0 && pr < 8) {
        for (int dc : {-1, 1})
            if (onBoard(pr, tc + dc) && b[pr * 8 + tc + dc] == pawn) return true;
    }

    // Knights.
    char knight = byWhite ? 'n' : 'N';
    for (int dr : {-2, -1, 1, 2})
        for (int dc : {-2, -1, 1, 2}) {
            if (std::abs(dr * dc) != 2) continue;
            if (onBoard(tr + dr, tc + dc) && b[(tr + dr) * 8 + tc + dc] == knight) return true;
        }

    // King.
    char king = byWhite ? 'k' : 'K';
    for (int dr = -1; dr <= 1; ++dr)
        for (int dc = -1; dc <= 1; ++dc) {
            if (!dr && !dc) continue;
            if (onBoard(tr + dr, tc + dc) && b[(tr + dr) * 8 + tc + dc] == king) return true;
        }

    // Sliding pieces: bishops/queens on diagonals, rooks/queens on files/ranks.
    char bishop = byWhite ? 'b' : 'B', rook = byWhite ? 'r' : 'R', queen = byWhite ? 'q' : 'Q';
    const int diag[4][2] = {{-1,-1},{-1,1},{1,-1},{1,1}};
    const int orth[4][2] = {{-1,0},{1,0},{0,-1},{0,1}};
    for (auto& d : diag) {
        for (int r = tr + d[0], c = tc + d[1]; onBoard(r, c); r += d[0], c += d[1]) {
            char p = b[r * 8 + c];
            if (p == '.') continue;
            if (p == bishop || p == queen) return true;
            break;
        }
    }
    for (auto& d : orth) {
        for (int r = tr + d[0], c = tc + d[1]; onBoard(r, c); r += d[0], c += d[1]) {
            char p = b[r * 8 + c];
            if (p == '.') continue;
            if (p == rook || p == queen) return true;
            break;
        }
    }
    return false;
}

int kingSquare(const Position& pos, bool white) {
    char king = white ? 'k' : 'K';
    for (int sq = 0; sq < 64; ++sq)
        if (pos.board[sq] == king) return sq;
    return -1;
}

bool inCheck(const Position& pos, bool white) {
    int ks = kingSquare(pos, white);
    return ks >= 0 && attacked(pos, ks, !white);
}

// ---------------------------------------------------------------------------
// Move generation (pseudo-legal; legality is filtered separately).
// ---------------------------------------------------------------------------
void addPawnMove(std::vector<Move>& out, int from, int to, bool white) {
    int last = white ? 0 : 7;  // promotion rank
    if (row(to) == last) {
        for (char pr : {'q', 'r', 'b', 'n'}) out.push_back({from, to, pr});
    } else {
        out.push_back({from, to, '.'});
    }
}

void genSlides(const Position& pos, int from, bool white,
               std::initializer_list<std::array<int,2>> dirs,
               std::vector<Move>& out) {
    int r = row(from), c = col(from);
    for (auto& d : dirs) {
        for (int rr = r + d[0], cc = c + d[1]; onBoard(rr, cc); rr += d[0], cc += d[1]) {
            int to = rr * 8 + cc;
            char p = pos.board[to];
            if (p == '.') { out.push_back({from, to, '.'}); continue; }
            if (isEnemy(p, white)) out.push_back({from, to, '.'});
            break;
        }
    }
}

std::vector<Move> pseudoMoves(const Position& pos) {
    std::vector<Move> out;
    bool white = pos.whiteToMove;
    const auto& b = pos.board;
    for (int from = 0; from < 64; ++from) {
        char piece = b[from];
        if (!isOwn(piece, white)) continue;
        int r = row(from), c = col(from);
        switch (lower(piece)) {
            case 'p': {
                int fwd = white ? -1 : 1;                 // forward in rows
                int startRank = white ? 6 : 1;
                int one = (r + fwd) * 8 + c;
                if (onBoard(r + fwd, c) && b[one] == '.') {
                    addPawnMove(out, from, one, white);
                    int two = (r + 2 * fwd) * 8 + c;
                    if (r == startRank && b[two] == '.') out.push_back({from, two, '.'});
                }
                for (int dc : {-1, 1}) {
                    int rr = r + fwd, cc = c + dc;
                    if (!onBoard(rr, cc)) continue;
                    int to = rr * 8 + cc;
                    if (isEnemy(b[to], white) || to == pos.ep)
                        addPawnMove(out, from, to, white);
                }
                break;
            }
            case 'n':
                for (int dr : {-2, -1, 1, 2})
                    for (int dc : {-2, -1, 1, 2}) {
                        if (std::abs(dr * dc) != 2) continue;
                        if (!onBoard(r + dr, c + dc)) continue;
                        int to = (r + dr) * 8 + c + dc;
                        if (!isOwn(b[to], white)) out.push_back({from, to, '.'});
                    }
                break;
            case 'b':
                genSlides(pos, from, white, {{-1,-1},{-1,1},{1,-1},{1,1}}, out);
                break;
            case 'r':
                genSlides(pos, from, white, {{-1,0},{1,0},{0,-1},{0,1}}, out);
                break;
            case 'q':
                genSlides(pos, from, white,
                          {{-1,-1},{-1,1},{1,-1},{1,1},{-1,0},{1,0},{0,-1},{0,1}}, out);
                break;
            case 'k': {
                for (int dr = -1; dr <= 1; ++dr)
                    for (int dc = -1; dc <= 1; ++dc) {
                        if (!dr && !dc) continue;
                        if (!onBoard(r + dr, c + dc)) continue;
                        int to = (r + dr) * 8 + c + dc;
                        if (!isOwn(b[to], white)) out.push_back({from, to, '.'});
                    }
                // Castling: king on its home square with the right still held
                // and not currently in check.
                if (pos.castle[from] && !attacked(pos, from, !white)) {
                    for (int dir : {1, -1}) {
                        int rookSq = from + (dir == 1 ? 3 : -4);
                        if (rookSq < 0 || rookSq > 63 || !pos.castle[rookSq]) continue;
                        if (b[from + dir] != '.' || b[from + 2 * dir] != '.') continue;
                        if (dir == -1 && b[from - 3] != '.') continue;      // b-file clear
                        if (attacked(pos, from + dir, !white)) continue;    // no passing through check
                        out.push_back({from, from + 2 * dir, '.'});
                    }
                }
                break;
            }
        }
    }
    return out;
}

// Apply a move, returning the new position. Handles captures, en passant,
// promotion, castling rook movement, and castle-right / ep-square updates.
Position makeMove(const Position& pos, const Move& m) {
    Position next = pos;
    bool white = pos.whiteToMove;
    char piece = next.board[m.from];
    char lp = lower(piece);

    // En-passant capture removes the pawn behind the target square.
    if (lp == 'p' && m.to == pos.ep && pos.ep >= 0)
        next.board[m.to + (white ? 8 : -8)] = '.';

    // Castling moves the rook to the far side of the king.
    if (lp == 'k' && std::abs(m.from - m.to) == 2) {
        int rookFrom = m.from + (m.to > m.from ? 3 : -4);
        int rookTo = (m.from + m.to) / 2;
        next.board[rookTo] = next.board[rookFrom];
        next.board[rookFrom] = '.';
    }

    // Any king or rook move, or a capture landing on a home square, clears the
    // relevant castling right.
    next.castle[m.from] = false;
    next.castle[m.to] = false;

    // En-passant target: only a two-square pawn push creates one.
    next.ep = (lp == 'p' && std::abs(m.from - m.to) == 16) ? (m.from + m.to) / 2 : -1;

    // Promotion keeps the moving side's colour (case).
    if (m.promo != '.')
        piece = white ? m.promo : static_cast<char>(std::toupper(static_cast<unsigned char>(m.promo)));

    next.board[m.to] = piece;
    next.board[m.from] = '.';
    next.whiteToMove = !white;
    return next;
}

// Pseudo-legal moves filtered to those that leave the mover's king safe.
std::vector<Move> legalMoves(const Position& pos) {
    std::vector<Move> legal;
    bool white = pos.whiteToMove;
    for (const Move& m : pseudoMoves(pos)) {
        Position next = makeMove(pos, m);
        if (!inCheck(next, white)) legal.push_back(m);
    }
    return legal;
}

// ---------------------------------------------------------------------------
// Search.
// ---------------------------------------------------------------------------
Clock::time_point gDeadline;
bool gStop = false;
long gNodes = 0;

inline bool timeUp() {
    if (gStop) return true;
    if ((gNodes & 2047) == 0 && Clock::now() >= gDeadline) gStop = true;
    return gStop;
}

// Order moves: winning captures / promotions first (MVV-LVA).
void orderMoves(const Position& pos, std::vector<Move>& moves) {
    std::stable_sort(moves.begin(), moves.end(), [&](const Move& a, const Move& b) {
        auto gain = [&](const Move& m) {
            int g = 0;
            char victim = pos.board[m.to];
            if (victim != '.') g = pieceValue(victim) * 16 - pieceValue(pos.board[m.from]);
            else if (m.to == pos.ep && lower(pos.board[m.from]) == 'p') g = 100 * 16;
            if (m.promo != '.') g += pieceValue(m.promo);
            return g;
        };
        return gain(a) > gain(b);
    });
}

// Quiescence search: extend along captures and promotions so the leaf
// evaluation is not taken in the middle of a tactical exchange.
int quiesce(const Position& pos, int alpha, int beta, int ply) {
    ++gNodes;
    if (timeUp()) return 0;

    int standPat = pos.whiteToMove ? evaluate(pos) : -evaluate(pos);
    if (ply >= kQuiesceCap) return standPat;
    if (standPat >= beta) return beta;
    if (standPat > alpha) alpha = standPat;

    std::vector<Move> moves = pseudoMoves(pos);
    // Keep only noisy, legal moves.
    std::vector<Move> noisy;
    for (const Move& m : moves) {
        bool capture = pos.board[m.to] != '.' ||
                       (m.to == pos.ep && lower(pos.board[m.from]) == 'p');
        if (!capture && m.promo == '.') continue;
        Position next = makeMove(pos, m);
        if (inCheck(next, pos.whiteToMove)) continue;
        noisy.push_back(m);
    }
    orderMoves(pos, noisy);

    for (const Move& m : noisy) {
        int score = -quiesce(makeMove(pos, m), -beta, -alpha, ply + 1);
        if (gStop) return 0;
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

// Negamax with alpha-beta. Returns the score from the side-to-move's view and,
// when `bestOut` is given (root only), the best move found.
int negamax(const Position& pos, int depth, int ply, int alpha, int beta, Move* bestOut) {
    ++gNodes;
    if (timeUp()) return 0;

    std::vector<Move> moves = legalMoves(pos);
    if (moves.empty())
        return inCheck(pos, pos.whiteToMove) ? -(kMate - ply) : 0;  // mate or stalemate

    if (depth == 0) return quiesce(pos, alpha, beta, ply);

    orderMoves(pos, moves);
    int best = -kInfinity;
    for (const Move& m : moves) {
        int score = -negamax(makeMove(pos, m), depth - 1, ply + 1, -beta, -alpha, nullptr);
        if (gStop) return 0;
        if (score > best) {
            best = score;
            if (bestOut) *bestOut = m;
        }
        if (best > alpha) alpha = best;
        if (alpha >= beta) break;
    }
    return best;
}

// Iterative deepening: search progressively deeper, keeping the best move from
// the last fully completed depth, until the budget or max depth is reached.
Move searchBestMove(const Position& pos, int maxDepth, int& scoreOut) {
    Move best{};
    int score = 0;
    bool haveMove = false;
    for (int depth = 1; depth <= maxDepth; ++depth) {
        Move candidate{};
        int s = negamax(pos, depth, 0, -kInfinity, kInfinity, &candidate);
        if (gStop) break;  // discard an incomplete depth
        best = candidate;
        score = s;
        haveMove = candidate.from >= 0;
    }
    scoreOut = score;
    return haveMove ? best : Move{};
}

}  // namespace

int main() {
    std::string board, side, castling, epTok;
    int depth;
    if (!(std::cin >> board >> side >> castling >> epTok >> depth)) return 1;
    if (board.size() != 64 || (side != "w" && side != "b")) return 1;

    Position pos;
    for (int i = 0; i < 64; ++i) {
        char c = board[i];
        if (c != '.' && !std::strchr("pnbrqkPNBRQK", c)) return 1;
        pos.board[i] = c;
    }
    pos.whiteToMove = (side == "w");

    pos.castle.fill(false);
    if (castling != "-") {
        size_t start = 0;
        while (start < castling.size()) {
            size_t comma = castling.find(',', start);
            std::string tok = castling.substr(start, comma == std::string::npos ? comma : comma - start);
            if (!tok.empty()) {
                try {
                    int sq = std::stoi(tok);
                    if (sq >= 0 && sq < 64) pos.castle[sq] = true;
                } catch (...) { return 1; }
            }
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
    }

    pos.ep = -1;
    if (epTok != "-") {
        try {
            int sq = std::stoi(epTok);
            if (sq >= 0 && sq < 64) pos.ep = sq;
        } catch (...) { return 1; }
    }

    if (depth < 1) depth = 1;
    if (depth > kMaxDepth) depth = kMaxDepth;

    // Budget well under the host's 2 s process timeout, leaving room for the
    // reply search below plus process spawn and I/O overhead.
    gDeadline = Clock::now() + std::chrono::milliseconds(1000);
    gStop = false;
    gNodes = 0;

    int score = 0;
    Move best = searchBestMove(pos, depth, score);

    // Opponent's best reply, for the client's replay feature.
    Move reply{-1, -1, '.'};
    if (best.from >= 0) {
        gStop = false;
        gDeadline = Clock::now() + std::chrono::milliseconds(250);
        Position after = makeMove(pos, best);
        int replyScore = 0;
        if (!legalMoves(after).empty())
            reply = searchBestMove(after, std::max(1, depth - 1), replyScore);
    }

    char promo = best.promo == '.' ? '-' : best.promo;
    std::cout << best.from << ' ' << best.to << ' ' << promo << ' '
              << score << ' ' << reply.from << ' ' << reply.to << '\n';
    return 0;
}
