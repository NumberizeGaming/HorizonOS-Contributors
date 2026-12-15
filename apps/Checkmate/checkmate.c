/* Checkmate - chess for HorizonOS.

   Play against the computer (as White or Black, three levels) or against a
   friend on the same computer. All the rules: castling, en passant,
   promotion, check, checkmate, stalemate, the fifty-move rule, threefold
   repetition and not enough pieces to mate.

   Click a piece, then where it should go. N: new game, U: undo, F: flip. */
#define HZAPP_APP
#include "../../sdk/hzapp.h"

#define W 690
#define H 520
#define SQ 58                                   /* square size */
#define BX 24                                   /* board position */
#define BY 24
#define PX 510                                  /* side panel */

/* ================================================================ the rules */
enum { EMPTY, PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING };    /* white > 0, black < 0 */
enum { F_CAPTURE = 1, F_EP = 2, F_CASTLE = 4, F_DOUBLE = 8 };
struct move { unsigned char from, to, promo, flags; };
struct pos {
    signed char b[64];                          /* square = rank * 8 + file; a1 = 0, h8 = 63 */
    int side;                                   /* 1 white, -1 black */
    int castle;                                 /* 1 white O-O, 2 white O-O-O, 4 black O-O, 8 black O-O-O */
    int ep;                                     /* the en passant square, or -1 */
    int half, full;                             /* fifty-move counter, move number */
    int king[2];                                /* [0] white, [1] black */
};
#define KIDX(side) ((side) > 0 ? 0 : 1)

static int on(int f, int r) { return f >= 0 && f < 8 && r >= 0 && r < 8; }
static const int kn[8][2] = { {1,2},{2,1},{2,-1},{1,-2},{-1,-2},{-2,-1},{-2,1},{-1,2} };
static const int kg[8][2] = { {1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1} };
static const int diag[4][2] = { {1,1},{1,-1},{-1,1},{-1,-1} };
static const int orth[4][2] = { {1,0},{-1,0},{0,1},{0,-1} };

/* is square sq attacked by side `by`? */
static int attacked(const struct pos *p, int sq, int by) {
    int f = sq & 7, r = sq >> 3;
    int pr = r - by;                                    /* a pawn of `by` attacking sq stands one rank behind */
    if (on(f - 1, pr) && p->b[pr * 8 + f - 1] == PAWN * by) return 1;
    if (on(f + 1, pr) && p->b[pr * 8 + f + 1] == PAWN * by) return 1;
    for (int i = 0; i < 8; i++) {
        int nf = f + kn[i][0], nr = r + kn[i][1];
        if (on(nf, nr) && p->b[nr * 8 + nf] == KNIGHT * by) return 1;
        nf = f + kg[i][0]; nr = r + kg[i][1];
        if (on(nf, nr) && p->b[nr * 8 + nf] == KING * by) return 1;
    }
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 2; k++) {
            const int *d = k ? orth[i] : diag[i];
            int nf = f + d[0], nr = r + d[1];
            while (on(nf, nr)) {
                int pc = p->b[nr * 8 + nf];
                if (pc) {
                    if (pc == QUEEN * by || pc == (k ? ROOK : BISHOP) * by) return 1;
                    break;
                }
                nf += d[0]; nr += d[1];
            }
        }
    return 0;
}
static int in_check(const struct pos *p, int side) { return attacked(p, p->king[KIDX(side)], -side); }

static void add(struct move *m, int *n, int from, int to, int promo, int flags) {
    m[*n].from = (unsigned char)from; m[*n].to = (unsigned char)to; m[*n].promo = (unsigned char)promo; m[*n].flags = (unsigned char)flags; (*n)++;
}
/* every move by the side to move that follows the piece rules (it may leave its own king in check) */
static int gen(const struct pos *p, struct move *m, int captures_only) {
    int n = 0, s = p->side;
    for (int sq = 0; sq < 64; sq++) {
        int pc = p->b[sq] * s;
        if (pc <= 0) continue;
        int f = sq & 7, r = sq >> 3;
        if (pc == PAWN) {
            int nr = r + s, last = s > 0 ? 7 : 0, start = s > 0 ? 1 : 6;
            if (on(f, nr) && !p->b[nr * 8 + f] && (!captures_only || nr == last)) {
                if (nr == last) for (int pr = QUEEN; pr >= KNIGHT; pr--) add(m, &n, sq, nr * 8 + f, pr, 0);
                else {
                    add(m, &n, sq, nr * 8 + f, 0, 0);
                    if (r == start && !p->b[(nr + s) * 8 + f] && !captures_only) add(m, &n, sq, (nr + s) * 8 + f, 0, F_DOUBLE);
                }
            }
            for (int df = -1; df <= 1; df += 2) {
                int tf = f + df;
                if (!on(tf, nr)) continue;
                int to = nr * 8 + tf;
                if (p->b[to] * s < 0) {
                    if (nr == last) for (int pr = QUEEN; pr >= KNIGHT; pr--) add(m, &n, sq, to, pr, F_CAPTURE);
                    else add(m, &n, sq, to, 0, F_CAPTURE);
                } else if (to == p->ep) add(m, &n, sq, to, 0, F_CAPTURE | F_EP);
            }
        } else if (pc == KNIGHT || pc == KING) {
            const int (*d)[2] = pc == KNIGHT ? kn : kg;
            for (int i = 0; i < 8; i++) {
                int nf = f + d[i][0], nr = r + d[i][1];
                if (!on(nf, nr)) continue;
                int t = p->b[nr * 8 + nf] * s;
                if (t > 0 || (captures_only && !t)) continue;
                add(m, &n, sq, nr * 8 + nf, 0, t ? F_CAPTURE : 0);
            }
            if (pc == KING && !captures_only) {                  /* castling */
                int home = s > 0 ? 4 : 60, ks = s > 0 ? 1 : 4, qs = s > 0 ? 2 : 8;
                if (sq == home && !in_check(p, s)) {
                    if ((p->castle & ks) && !p->b[home + 1] && !p->b[home + 2] && p->b[home + 3] == ROOK * s &&
                        !attacked(p, home + 1, -s) && !attacked(p, home + 2, -s)) add(m, &n, sq, home + 2, 0, F_CASTLE);
                    if ((p->castle & qs) && !p->b[home - 1] && !p->b[home - 2] && !p->b[home - 3] && p->b[home - 4] == ROOK * s &&
                        !attacked(p, home - 1, -s) && !attacked(p, home - 2, -s)) add(m, &n, sq, home - 2, 0, F_CASTLE);
                }
            }
        } else {
            for (int i = 0; i < 8; i++) {
                const int *d = i < 4 ? diag[i] : orth[i - 4];
                if ((i < 4 && pc == ROOK) || (i >= 4 && pc == BISHOP)) continue;
                int nf = f + d[0], nr = r + d[1];
                while (on(nf, nr)) {
                    int t = p->b[nr * 8 + nf] * s;
                    if (t > 0) break;
                    if (t < 0 || !captures_only) add(m, &n, sq, nr * 8 + nf, 0, t ? F_CAPTURE : 0);
                    if (t) break;
                    nf += d[0]; nr += d[1];
                }
            }
        }
    }
    return n;
}

/* castling rights lost when a piece leaves or lands on these squares */
static int castle_mask(int sq) {
    switch (sq) { case 0: return 2; case 4: return 3; case 7: return 1; case 56: return 8; case 60: return 12; case 63: return 4; }
    return 0;
}
static void make(struct pos *p, struct move m) {
    int s = p->side, pc = p->b[m.from];
    int moved = pc * s;
    p->half = (moved == PAWN || p->b[m.to] || (m.flags & F_EP)) ? 0 : p->half + 1;
    p->b[m.to] = (signed char)(m.promo ? m.promo * s : pc);
    p->b[m.from] = 0;
    if (m.flags & F_EP) p->b[m.to - 8 * s] = 0;
    if (m.flags & F_CASTLE) {
        if (m.to > m.from) { p->b[m.from + 1] = p->b[m.from + 3]; p->b[m.from + 3] = 0; }
        else { p->b[m.from - 1] = p->b[m.from - 4]; p->b[m.from - 4] = 0; }
    }
    if (moved == KING) p->king[KIDX(s)] = m.to;
    p->castle &= ~(castle_mask(m.from) | castle_mask(m.to));
    p->ep = (m.flags & F_DOUBLE) ? m.from + 8 * s : -1;
    if (s < 0) p->full++;
    p->side = -s;
}
/* legal moves only */
static int legal(const struct pos *p, struct move *out) {
    struct move m[256]; int n = gen(p, m, 0), k = 0;
    for (int i = 0; i < n; i++) {
        struct pos q = *p; make(&q, m[i]);
        if (!in_check(&q, p->side)) out[k++] = m[i];
    }
    return k;
}
static void start_pos(struct pos *p) {
    static const signed char back[8] = { ROOK, KNIGHT, BISHOP, QUEEN, KING, BISHOP, KNIGHT, ROOK };
    for (int i = 0; i < 64; i++) p->b[i] = 0;
    for (int f = 0; f < 8; f++) { p->b[f] = back[f]; p->b[8 + f] = PAWN; p->b[48 + f] = -PAWN; p->b[56 + f] = (signed char)-back[f]; }
    p->side = 1; p->castle = 15; p->ep = -1; p->half = 0; p->full = 1; p->king[0] = 4; p->king[1] = 60;
}

/* a position's fingerprint, for threefold repetition */
static hz_u32 zob[13][64], zob_side, zob_castle[16], zob_ep[8];
static void zob_init(void) {
    hz_u32 x = 0x9E3779B9u;
    #define NEXT (x ^= x << 13, x ^= x >> 17, x ^= x << 5, x)
    for (int i = 0; i < 13; i++) for (int k = 0; k < 64; k++) zob[i][k] = NEXT;
    zob_side = NEXT;
    for (int i = 0; i < 16; i++) zob_castle[i] = NEXT;
    for (int i = 0; i < 8; i++) zob_ep[i] = NEXT;
    #undef NEXT
}
static hz_u32 hash(const struct pos *p) {
    hz_u32 h = p->side > 0 ? 0 : zob_side;
    for (int i = 0; i < 64; i++) if (p->b[i]) h ^= zob[p->b[i] + 6][i];
    h ^= zob_castle[p->castle];
    if (p->ep >= 0) h ^= zob_ep[p->ep & 7];
    return h;
}

/* ================================================================ the computer player */
static const int value[7] = { 0, 100, 320, 330, 500, 900, 0 };
static int iabs(int v) { return v < 0 ? -v : v; }

static int endgame(const struct pos *p) {               /* no queens, or little left */
    int mat = 0;
    for (int i = 0; i < 64; i++) { int t = iabs(p->b[i]); if (t == QUEEN) return 0; if (t != KING && t != PAWN) mat += value[t]; }
    return mat <= 1300;
}
/* the score from White's side: material and where the pieces stand */
static int evaluate(const struct pos *p) {
    int score = 0, eg = endgame(p);
    for (int sq = 0; sq < 64; sq++) {
        int pc = p->b[sq];
        if (!pc) continue;
        int s = pc > 0 ? 1 : -1, t = pc * s;
        int f = sq & 7, r = s > 0 ? sq >> 3 : 7 - (sq >> 3);       /* rank from that side's own view */
        int cd = (iabs(2 * f - 7) + iabs(2 * r - 7)) / 2;           /* distance from the centre, 1..7 */
        int v = value[t];
        switch (t) {
        case PAWN: v += (r - 1) * (eg ? 12 : 6) + ((f == 3 || f == 4) && r >= 3 ? 12 : 0); break;
        case KNIGHT: v += 20 - 6 * cd; break;
        case BISHOP: v += 10 - 3 * cd; break;
        case ROOK: v += r == 6 ? 15 : 0; break;
        case QUEEN: v += 5 - cd; break;
        case KING: v += eg ? 20 - 6 * cd : (r == 0 ? ((f <= 2 || f >= 6) ? 25 : 0) : -12 * r); break;
        }
        score += v * s;
    }
    return score;
}

#define MATE 30000
struct search { hz_u32 nodes, limit; int stop; };

static int order_score(const struct pos *p, struct move m) {
    int s = 0;
    if (m.flags & F_CAPTURE) s += 10 * value[iabs(p->b[m.to]) ? iabs(p->b[m.to]) : PAWN] - value[iabs(p->b[m.from])] / 10 + 1000;
    if (m.promo) s += value[m.promo] + 900;
    return s;
}
static void sort_moves(const struct pos *p, struct move *m, int n) {
    int sc[256];
    for (int i = 0; i < n; i++) sc[i] = order_score(p, m[i]);
    for (int i = 1; i < n; i++) {                       /* insertion sort, best first */
        struct move mv = m[i]; int v = sc[i], k = i - 1;
        while (k >= 0 && sc[k] < v) { m[k + 1] = m[k]; sc[k + 1] = sc[k]; k--; }
        m[k + 1] = mv; sc[k + 1] = v;
    }
}
static int quiesce(struct search *se, const struct pos *p, int alpha, int beta, int depth) {
    se->nodes++;
    int stand = evaluate(p) * p->side;
    if (stand >= beta) return stand;
    if (stand > alpha) alpha = stand;
    if (depth <= 0 || se->nodes > se->limit) return alpha;
    struct move m[256]; int n = gen(p, m, 1);
    sort_moves(p, m, n);
    for (int i = 0; i < n; i++) {
        struct pos q = *p; make(&q, m[i]);
        if (in_check(&q, p->side)) continue;
        int v = -quiesce(se, &q, -beta, -alpha, depth - 1);
        if (v >= beta) return v;
        if (v > alpha) alpha = v;
    }
    return alpha;
}
static int negamax(struct search *se, const struct pos *p, int depth, int alpha, int beta, int ply) {
    if (depth <= 0) return quiesce(se, p, alpha, beta, 6);
    se->nodes++;
    if (p->half >= 100) return 0;
    struct move m[256]; int n = gen(p, m, 0), legal_n = 0, best = -MATE;
    sort_moves(p, m, n);
    for (int i = 0; i < n; i++) {
        struct pos q = *p; make(&q, m[i]);
        if (in_check(&q, p->side)) continue;
        legal_n++;
        int v = -negamax(se, &q, depth - 1, -beta, -alpha, ply + 1);
        if (v > best) best = v;
        if (v > alpha) alpha = v;
        if (alpha >= beta) break;
        if (se->nodes > se->limit) break;
    }
    if (!legal_n) return in_check(p, p->side) ? -MATE + ply : 0;
    return best;
}
/* level 0 easy, 1 normal, 2 hard */
static struct move think(const struct pos *p, int level) {
    struct move m[256]; int n = legal(p, m);
    struct move best = m[0];
    if (n <= 1) return best;
    sort_moves(p, m, n);
    /* iterative deepening: search 1 move deep, then 2, ... and keep the answer
       of the deepest search that finished inside the node budget */
    struct search se = { 0, level == 0 ? 20000 : level == 1 ? 250000 : 900000, 0 };
    int max_depth = level == 0 ? 1 : level == 1 ? 3 : 4;
    /* a little randomness picks between moves that score about the same (on
       Easy, between moves up to 60 points apart). The search window stays on
       the true scores, so moves inside the noise range get exact values. */
    int noise = level == 0 ? 61 : 3;
    for (int depth = 1; depth <= max_depth; depth++) {
        int alpha = -MATE - 1, best_key = -2 * MATE, best_v = -MATE - 1, best_i = 0;
        for (int i = 0; i < n && se.nodes <= se.limit; i++) {
            struct pos q = *p; make(&q, m[i]);
            int v = -negamax(&se, &q, depth - 1, -MATE - 1, -alpha, 1);
            int key = v + (int)(hz->random() % (hz_u32)noise);
            if (key > best_key) { best_key = key; best_v = v; best_i = i; }
            if (v - noise > alpha) alpha = v - noise;
        }
        if (se.nodes > se.limit && depth > 1) break;                 /* ran out: keep the last whole answer */
        best = m[best_i];
        /* search the best move first next time: it makes the cut-offs come sooner */
        struct move t = m[best_i];
        for (int i = best_i; i > 0; i--) m[i] = m[i - 1];
        m[0] = t;
        if (best_v > MATE - 100) break;                              /* a forced mate is found */
    }
    return best;
}

/* ================================================================ notation */
static void square_name(int sq, char *out) { out[0] = (char)('a' + (sq & 7)); out[1] = (char)('1' + (sq >> 3)); out[2] = 0; }
static void san(const struct pos *p, struct move mv, char *out) {
    int n = 0, t = iabs(p->b[mv.from]);
    if (mv.flags & F_CASTLE) { const char *c = mv.to > mv.from ? "O-O" : "O-O-O"; while (*c) out[n++] = *c++; }
    else {
        if (t != PAWN) {
            out[n++] = " PNBRQK"[t];
            struct move m[256]; int k = legal(p, m), same_file = 0, same_rank = 0, other = 0;
            for (int i = 0; i < k; i++)
                if (m[i].to == mv.to && m[i].from != mv.from && iabs(p->b[m[i].from]) == t) {
                    other = 1;
                    if ((m[i].from & 7) == (mv.from & 7)) same_file = 1;
                    if ((m[i].from >> 3) == (mv.from >> 3)) same_rank = 1;
                }
            if (other) {
                if (!same_file) out[n++] = (char)('a' + (mv.from & 7));
                else if (!same_rank) out[n++] = (char)('1' + (mv.from >> 3));
                else { out[n++] = (char)('a' + (mv.from & 7)); out[n++] = (char)('1' + (mv.from >> 3)); }
            }
        } else if (mv.flags & F_CAPTURE) out[n++] = (char)('a' + (mv.from & 7));
        if (mv.flags & F_CAPTURE) out[n++] = 'x';
        char sq[3]; square_name(mv.to, sq); out[n++] = sq[0]; out[n++] = sq[1];
        if (mv.promo) { out[n++] = '='; out[n++] = " PNBRQK"[mv.promo]; }
    }
    struct pos q = *p; make(&q, mv);
    if (in_check(&q, q.side)) { struct move m[256]; out[n++] = legal(&q, m) ? '+' : '#'; }
    out[n] = 0;
}

/* ================================================================ the game */
#define MAXPLY 600
enum { MODE_WHITE, MODE_BLACK, MODE_TWO };              /* you play White / Black against the computer, or two players */
enum { ONGOING, MATED, STALEMATE, FIFTY, REPEAT, MATERIAL };
struct game {
    struct pos hist[MAXPLY + 1]; char sans[MAXPLY][10]; hz_u32 hashes[MAXPLY + 1];
    int ply;                                    /* hist[ply] is the position now */
    int mode, level, flipped, result;
    int sel;                                    /* selected square, or -1 */
    struct move moves[256]; int nmoves;         /* legal moves now */
    int last_from, last_to;
    int promo_pending; struct move promo_move;  /* asking which piece */
    int thinking;                               /* 1: say so this frame, 2: think now */
    int pressed;
};
#define NOW(g) (&(g)->hist[(g)->ply])

static int computer_turn(struct game *g) {
    if (g->result != ONGOING || g->mode == MODE_TWO) return 0;
    return NOW(g)->side == (g->mode == MODE_WHITE ? -1 : 1);
}
static int insufficient(const struct pos *p) {
    int minors = 0;
    for (int i = 0; i < 64; i++) {
        int t = iabs(p->b[i]);
        if (t == PAWN || t == ROOK || t == QUEEN) return 0;
        if (t == KNIGHT || t == BISHOP) minors++;
    }
    return minors <= 1;
}
static void refresh(struct game *g) {
    struct pos *p = NOW(g);
    g->nmoves = legal(p, g->moves);
    g->sel = -1;
    g->result = ONGOING;
    if (!g->nmoves) g->result = in_check(p, p->side) ? MATED : STALEMATE;
    else if (p->half >= 100) g->result = FIFTY;
    else if (insufficient(p)) g->result = MATERIAL;
    else {
        int same = 0;
        for (int i = g->ply; i >= 0 && i >= g->ply - p->half; i -= 2) if (g->hashes[i] == g->hashes[g->ply]) same++;
        if (same >= 3) g->result = REPEAT;
    }
    if (computer_turn(g)) g->thinking = 1;
}
static void new_game(struct game *g) {
    g->ply = 0; start_pos(&g->hist[0]); g->hashes[0] = hash(&g->hist[0]);
    g->last_from = g->last_to = -1; g->promo_pending = 0; g->thinking = 0;
    g->flipped = g->mode == MODE_BLACK;
    refresh(g);
}
static void do_move(struct game *g, struct move m) {
    if (g->ply >= MAXPLY) return;
    struct pos *p = NOW(g);
    san(p, m, g->sans[g->ply]);
    int capture = m.flags & F_CAPTURE;
    g->hist[g->ply + 1] = *p;
    make(&g->hist[g->ply + 1], m);
    g->ply++;
    g->hashes[g->ply] = hash(NOW(g));
    g->last_from = m.from; g->last_to = m.to;
    refresh(g);
    if (g->result == MATED) { hz->tone(523, 150, HZ_TRIANGLE, 0); hz->tone(659, 150, HZ_TRIANGLE, 160); hz->tone(784, 300, HZ_TRIANGLE, 320); }
    else if (in_check(NOW(g), NOW(g)->side)) hz->tone(880, 120, HZ_TRIANGLE, 0);
    else hz->tone(capture ? 180 : 330, capture ? 90 : 40, capture ? HZ_NOISE : HZ_TRIANGLE, 0);
}
static void undo(struct game *g) {
    if (!g->ply) return;
    g->ply--;
    if (g->mode != MODE_TWO && computer_turn(g) && g->ply) g->ply--;    /* take back the computer's reply too */
    g->last_from = g->last_to = -1;
    g->promo_pending = 0;
    refresh(g);
}

/* ================================================================ drawing */
/* 16x16 pieces: # outline, o filled, space clear */
static const char art[7][16][17] = {
    {{0}},
    { "                ", "                ", "                ", "      ####      ", "     #oooo#     ", "     #oooo#     ",
      "      #oo#      ", "     #oooo#     ", "      #oo#      ", "      #oo#      ", "     #oooo#     ", "    #oooooo#    ",
      "   #oooooooo#   ", "   #oooooooo#   ", "   ##########   ", "                " },
    { "                ", "                ", "      ## #      ", "     #oo#o#     ", "    #oooooo#    ", "   #oo#ooooo#   ",
      "  #oooooooooo#  ", "  #ooooo#oooo#  ", "   ###  #oooo#  ", "       #ooooo#  ", "      #oooooo#  ", "     #ooooooo#  ",
      "    #oooooooo#  ", "   #ooooooooo#  ", "   ###########  ", "                " },
    { "                ", "       ##       ", "      #oo#      ", "       ##       ", "      #oo#      ", "     #oo#o#     ",
      "    #oo#ooo#    ", "    #o#oooo#    ", "    #oooooo#    ", "     #oooo#     ", "      #oo#      ", "     #oooo#     ",
      "    #oooooo#    ", "   #oooooooo#   ", "   ##########   ", "                " },
    { "                ", "                ", "  ##  ####  ##  ", "  #o##oooo##o#  ", "  #oooooooooo#  ", "   #oooooooo#   ",
      "    #oooooo#    ", "    #oooooo#    ", "    #oooooo#    ", "    #oooooo#    ", "    #oooooo#    ", "   #oooooooo#   ",
      "  #oooooooooo#  ", "  #oooooooooo#  ", "  ############  ", "                " },
    { "                ", "  #    ##    #  ", " #o#  #oo#  #o# ", "  #o# #oo# #o#  ", "  #oo#oooo#oo#  ", "  #oooooooooo#  ",
      "   #oooooooo#   ", "   #oooooooo#   ", "    #oooooo#    ", "    #oooooo#    ", "     #oooo#     ", "    #oooooo#    ",
      "   #oooooooo#   ", "  #oooooooooo#  ", "  ############  ", "                " },
    { "       ##       ", "      #oo#      ", "     ##oo##     ", "    #oooooo#    ", "     ##oo##     ", "   ###oooo###   ",
      "  #oooooooooo#  ", "  #oooooooooo#  ", "   #oooooooo#   ", "    #oooooo#    ", "    #oooooo#    ", "   #oooooooo#   ",
      "  #oooooooooo#  ", "  #oooooooooo#  ", "  ############  ", "                " },
};
static void draw_piece(hz_window *w, int pc, int x, int y, int scale) {
    int t = iabs(pc);
    hz_color fill = pc > 0 ? HZ_RGB(250, 246, 236) : HZ_RGB(46, 44, 52);
    hz_color line = pc > 0 ? HZ_RGB(30, 28, 26) : HZ_RGB(225, 222, 230);
    for (int r = 0; r < 16; r++) {
        const char *row = art[t][r];
        for (int c = 0; c < 16 && row[c];) {
            char ch = row[c]; int c0 = c;
            while (c < 16 && row[c] == ch) c++;
            if (ch != ' ') hz->fill(w, x + c0 * scale, y + r * scale, (c - c0) * scale, scale, ch == '#' ? line : fill);
        }
    }
}
static void sq_xy(struct game *g, int sq, int *x, int *y) {
    int f = sq & 7, r = sq >> 3;
    if (g->flipped) { f = 7 - f; r = 7 - r; }
    *x = BX + f * SQ; *y = BY + (7 - r) * SQ;
}
static int sq_at(struct game *g, int x, int y) {
    if (x < BX || y < BY || x >= BX + 8 * SQ || y >= BY + 8 * SQ) return -1;
    int f = (x - BX) / SQ, r = 7 - (y - BY) / SQ;
    if (g->flipped) { f = 7 - f; r = 7 - r; }
    return r * 8 + f;
}

/* the side panel's buttons */
enum { B_NEW = 1, B_UNDO, B_FLIP, B_M_WHITE, B_M_BLACK, B_M_TWO, B_EASY, B_NORMAL, B_HARD, B_PQ, B_PR, B_PB, B_PN };
struct btn { int x, y, w, h, id; const char *label; };
static int buttons(struct game *g, struct btn *b) {
    int n = 0;
    if (g->promo_pending) {
        b[n++] = (struct btn){ PX, 150, 78, 70, B_PQ, "" }; b[n++] = (struct btn){ PX + 84, 150, 78, 70, B_PR, "" };
        b[n++] = (struct btn){ PX, 226, 78, 70, B_PB, "" }; b[n++] = (struct btn){ PX + 84, 226, 78, 70, B_PN, "" };
        return n;
    }
    b[n++] = (struct btn){ PX, 92, 162, 24, B_M_WHITE, "Me (White) vs PC" };
    b[n++] = (struct btn){ PX, 120, 162, 24, B_M_BLACK, "Me (Black) vs PC" };
    b[n++] = (struct btn){ PX, 148, 162, 24, B_M_TWO, "Two players" };
    if (g->mode != MODE_TWO) {
        b[n++] = (struct btn){ PX, 182, 52, 24, B_EASY, "Easy" };
        b[n++] = (struct btn){ PX + 55, 182, 52, 24, B_NORMAL, "Okay" };
        b[n++] = (struct btn){ PX + 110, 182, 52, 24, B_HARD, "Hard" };
    }
    b[n++] = (struct btn){ PX, 216, 52, 26, B_NEW, "New" };
    b[n++] = (struct btn){ PX + 55, 216, 52, 26, B_UNDO, "Undo" };
    b[n++] = (struct btn){ PX + 110, 216, 52, 26, B_FLIP, "Flip" };
    return n;
}
static int btn_on(struct game *g, int id) {
    return (id == B_M_WHITE && g->mode == MODE_WHITE) || (id == B_M_BLACK && g->mode == MODE_BLACK) || (id == B_M_TWO && g->mode == MODE_TWO) ||
           (id == B_EASY && g->level == 0) || (id == B_NORMAL && g->level == 1) || (id == B_HARD && g->level == 2);
}

static void status_text(struct game *g, char *out, int size, hz_color *c) {
    struct pos *p = NOW(g);
    const char *who = p->side > 0 ? "White" : "Black", *other = p->side > 0 ? "Black" : "White";
    *c = HZ_RGB(230, 232, 245);
    switch (g->result) {
    case MATED: hz->format(out, size, "Checkmate! %s wins.", other); *c = HZ_RGB(255, 210, 90); return;
    case STALEMATE: hz->format(out, size, "Stalemate: a draw."); return;
    case FIFTY: hz->format(out, size, "Draw: fifty moves with no capture or pawn move."); return;
    case REPEAT: hz->format(out, size, "Draw: the same position three times."); return;
    case MATERIAL: hz->format(out, size, "Draw: not enough pieces to mate."); return;
    }
    if (g->promo_pending) { hz->format(out, size, "Promote to which piece?"); *c = HZ_RGB(255, 210, 90); return; }
    if (computer_turn(g)) { hz->format(out, size, "Thinking..."); *c = HZ_RGB(150, 200, 255); return; }
    int chk = in_check(p, p->side);
    if (g->mode == MODE_TWO) hz->format(out, size, "%s to move%s", who, chk ? ": check!" : ".");
    else hz->format(out, size, "Your move%s", chk ? ": check!" : ".");
    if (chk) *c = HZ_RGB(255, 120, 110);
}

static void paint(hz_window *w) {
    struct game *g = hz->window_data(w);
    struct pos *p = NOW(g);
    hz->fill(w, 0, 0, W, H, HZ_RGB(34, 30, 28));
    hz->fill(w, BX - 6, BY - 6, 8 * SQ + 12, 8 * SQ + 12, HZ_RGB(92, 62, 40));
    int check_sq = in_check(p, p->side) ? p->king[KIDX(p->side)] : -1;
    for (int sq = 0; sq < 64; sq++) {
        int x, y; sq_xy(g, sq, &x, &y);
        int light = ((sq & 7) + (sq >> 3)) & 1;
        hz_color c = light ? HZ_RGB(238, 216, 180) : HZ_RGB(176, 132, 96);
        if (sq == g->last_from || sq == g->last_to) c = light ? HZ_RGB(240, 226, 130) : HZ_RGB(200, 176, 80);
        if (sq == g->sel) c = HZ_RGB(130, 186, 110);
        if (sq == check_sq) c = HZ_RGB(230, 90, 80);
        hz->fill(w, x, y, SQ, SQ, c);
        if (p->b[sq]) draw_piece(w, p->b[sq], x + 5, y + 4, 3);
    }
    if (g->sel >= 0)                                    /* where the selected piece can go */
        for (int i = 0; i < g->nmoves; i++) if (g->moves[i].from == g->sel) {
            int x, y; sq_xy(g, g->moves[i].to, &x, &y);
            if (p->b[g->moves[i].to]) hz->rect(w, x + 2, y + 2, SQ - 4, SQ - 4, HZ_RGB(60, 120, 60));
            else hz->circle(w, x + SQ / 2, y + SQ / 2, 7, HZ_RGB(70, 130, 70), 1);
        }
    for (int i = 0; i < 8; i++) {                       /* a-h and 1-8 */
        char t[2] = { (char)('a' + (g->flipped ? 7 - i : i)), 0 };
        hz->text(w, BX + i * SQ + SQ / 2 - 4, BY + 8 * SQ + 4, t, HZ_RGB(200, 180, 150), 1);
        t[0] = (char)('8' - (g->flipped ? 7 - i : i));
        hz->text(w, BX - 18, BY + i * SQ + SQ / 2 - 8, t, HZ_RGB(200, 180, 150), 1);
    }
    /* the panel */
    hz->text(w, PX, 20, "Checkmate", HZ_RGB(255, 220, 150), 2);
    char st[80]; hz_color sc; status_text(g, st, sizeof st, &sc);
    /* wrap the status over two lines if needed */
    int len = 0; while (st[len]) len++;
    if (len > 21) {
        int cut = 21; while (cut > 0 && st[cut] != ' ') cut--;
        if (!cut) cut = 21;
        char a[40]; for (int i = 0; i < cut; i++) a[i] = st[i]; a[cut] = 0;
        hz->text(w, PX, 54, a, sc, 1); hz->text(w, PX, 70, st + cut + (st[cut] == ' '), sc, 1);
    } else hz->text(w, PX, 58, st, sc, 1);
    struct btn b[16]; int n = buttons(g, b);
    for (int i = 0; i < n; i++) hz->button(w, b[i].x, b[i].y, b[i].w, b[i].h, b[i].label, g->pressed == b[i].id || btn_on(g, b[i].id));
    if (g->promo_pending) {
        static const int pieces[4] = { QUEEN, ROOK, BISHOP, KNIGHT };
        for (int i = 0; i < 4; i++) draw_piece(w, pieces[i] * p->side, b[i].x + 15, b[i].y + 11, 3);
        return;
    }
    /* the moves so far, the last ones */
    hz->text(w, PX, 254, "Moves", HZ_RGB(150, 140, 130), 1);
    int lines = (g->ply + 1) / 2, show = 13, first = lines > show ? lines - show : 0;
    for (int l = first; l < lines; l++) {
        char t[40];
        hz->format(t, sizeof t, "%d. %s", l + 1, g->sans[l * 2]);
        int y = 274 + (l - first) * 17;
        hz->text(w, PX, y, t, HZ_RGB(220, 214, 205), 1);
        if (l * 2 + 1 < g->ply) hz->text(w, PX + 96, y, g->sans[l * 2 + 1], HZ_RGB(220, 214, 205), 1);
    }
    if (!g->ply) hz->text(w, PX, 274, "None yet.", HZ_RGB(120, 112, 104), 1);
    hz->text(w, PX, H - 22, "N new  U undo  F flip", HZ_RGB(110, 100, 92), 1);
}

/* ================================================================ input */
static void act(struct game *g, int id) {
    switch (id) {
    case B_NEW: new_game(g); break;
    case B_UNDO: undo(g); break;
    case B_FLIP: g->flipped = !g->flipped; break;
    case B_M_WHITE: g->mode = MODE_WHITE; new_game(g); break;
    case B_M_BLACK: g->mode = MODE_BLACK; new_game(g); break;
    case B_M_TWO: g->mode = MODE_TWO; new_game(g); break;
    case B_EASY: g->level = 0; break;
    case B_NORMAL: g->level = 1; break;
    case B_HARD: g->level = 2; break;
    case B_PQ: case B_PR: case B_PB: case B_PN: {
        static const int pc[4] = { QUEEN, ROOK, BISHOP, KNIGHT };
        struct move m = g->promo_move; m.promo = (unsigned char)pc[id - B_PQ];
        g->promo_pending = 0;
        do_move(g, m);
        break; }
    }
    hz->redraw();
}
static void click_square(struct game *g, int sq) {
    struct pos *p = NOW(g);
    if (g->result != ONGOING || computer_turn(g) || g->promo_pending) return;
    if (g->sel >= 0) {
        for (int i = 0; i < g->nmoves; i++) {
            struct move m = g->moves[i];
            if (m.from != g->sel || m.to != sq) continue;
            if (m.promo) { g->promo_pending = 1; g->promo_move = m; g->sel = -1; hz->redraw(); return; }
            do_move(g, m); hz->redraw(); return;
        }
    }
    g->sel = (sq >= 0 && p->b[sq] * p->side > 0) ? sq : -1;
    hz->redraw();
}
static void mouse(hz_window *w, int x, int y, int buttons_, int kind) {
    struct game *g = hz->window_data(w);
    struct btn b[16]; int n = buttons(g, b), hit = 0;
    for (int i = 0; i < n; i++) if (x >= b[i].x && x < b[i].x + b[i].w && y >= b[i].y && y < b[i].y + b[i].h) hit = b[i].id;
    if (kind == HZ_MOUSE_DOWN || kind == HZ_DOUBLE_CLICK) {
        if (hit) { g->pressed = hit; hz->redraw(); }
        else { int sq = sq_at(g, x, y); if (sq >= 0) click_square(g, sq); }
    } else if (kind == HZ_MOUSE_UP && g->pressed) {
        int id = g->pressed; g->pressed = 0;
        if (hit == id) act(g, id);
        hz->redraw();
    }
}
static void key(hz_window *w, int k, int mods) {
    struct game *g = hz->window_data(w);
    if (k == HZ_KEY_ESC) { if (g->sel >= 0) { g->sel = -1; hz->redraw(); } else hz->window_close(w); return; }
    if (k == 'n' || k == 'N') act(g, B_NEW);
    else if (k == 'u' || k == 'U') act(g, B_UNDO);
    else if (k == 'f' || k == 'F') act(g, B_FLIP);
}
static void tick(hz_window *w) {
    struct game *g = hz->window_data(w);
    if (!g->thinking) return;
    if (!computer_turn(g)) { g->thinking = 0; return; }
    if (g->thinking == 1) { g->thinking = 2; hz->redraw(); return; }   /* let "Thinking..." show first */
    g->thinking = 0;
    do_move(g, think(NOW(g), g->level));
    hz->redraw();
}
static void closed(hz_window *w) { hz->free(hz->window_data(w)); }

HZ_MAIN {
    struct game *g = hz->alloc(sizeof *g);
    if (!g) return 1;
    zob_init();
    g->mode = MODE_WHITE; g->level = 1;
    new_game(g);
    static const struct hz_handlers h = { paint, key, mouse, tick, closed };
    if (!hz->window_open("Checkmate", W, H, &h, g)) { hz->free(g); return 2; }
    return 0;
}
