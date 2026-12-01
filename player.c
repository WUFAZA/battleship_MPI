#include "player.h"
#include "protocol.h"
#include "board.h"
#include <mpi.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    int stack[BOARD_SIZE];
    int top;
} TargetQueue;

static void push_neighbors(TargetQueue *tq, int idx, const int enemy_board[BOARD_SIZE]) {
    int r = to_row(idx);
    int c = to_col(idx);
    int dr[4] = {-1, 1, 0, 0};
    int dc[4] = {0, 0, -1, 1};

    for (int i = 0; i < 4; i++) {
        int nr = r + dr[i];
        int nc = c + dc[i];
        if (nr >= 0 && nr < BOARD_DIM && nc >= 0 && nc < BOARD_DIM) {
            int n_idx = to_index(nr, nc);
            if (enemy_board[n_idx] == 0 && tq->top < BOARD_SIZE) {
                tq->stack[tq->top++] = n_idx;
            }
        }
    }
}

// Non-mutating random scan used during communication/computation overlap
static int pick_random_unvisited(const int enemy_board[BOARD_SIZE]) {
    int unvisited[BOARD_SIZE];
    int count = 0;
    for (int i = 0; i < BOARD_SIZE; i++) {
        if (enemy_board[i] == 0) unvisited[count++] = i;
    }
    return (count > 0) ? unvisited[rand() % count] : 0;
}

static int choose_next_shot(TargetQueue *tq, const int enemy_board[BOARD_SIZE]) {
    while (tq->top > 0) {
        int candidate = tq->stack[--tq->top];
        if (enemy_board[candidate] == 0) return candidate;
    }
    return pick_random_unvisited(enemy_board);
}

// Builds a diagonal Carrier board (invalid geometry) for the cheating player test
static void build_diagonal_cheat_board(int board[BOARD_SIZE]) {
    board_place_random(board);
    for (int i = 0; i < BOARD_SIZE; i++) {
        if (board[i] == 1) board[i] = 0; // Remove valid Carrier (Ship 1, len 6)
    }
    // Overwrite 6 diagonal cells (invalid geometry)
    for (int k = 0; k < 6; k++) {
        board[to_index(k, k)] = 1;
    }
}

static void finish_and_print_token(int rank, const int own_board[BOARD_SIZE], const int enemy_board[BOARD_SIZE]) {
    int token = 0;
    MPI_Recv(&token, 1, MPI_INT, 0, TAG_PRINT_TOKEN, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
    char label[48];
    snprintf(label, sizeof(label), "Final Board | Player Rank %d", rank);
    board_print(label, own_board, enemy_board);
    MPI_Send(&token, 1, MPI_INT, 0, TAG_PRINT_TOKEN, MPI_COMM_WORLD);
}

void run_player(int rank, int cheat_mode, int *out_shots, int *out_hits) {
    int own_board[BOARD_SIZE];
    int enemy_board[BOARD_SIZE];
    board_clear(enemy_board);

    TargetQueue tq = {.top = 0};
    int shots_fired = 0;
    int hits_landed = 0;
    int is_cheater = (cheat_mode && rank == 2);

    // 1. Placement Phase
    // The ack is received with MPI_ANY_TAG so that a TAG_END sent by the referee
    // (e.g. 3 invalid boards) can never be left unread while we wait for an ack.
    int accepted = 0;
    int early_end = 0;
    int attempt = 0;
    while (!accepted) {
        attempt++;
        if (is_cheater && attempt == 1) {
            board_clear(own_board); // Cheat 1: Empty board (0 cells != 41)
        } else if (is_cheater && attempt == 2) {
            build_diagonal_cheat_board(own_board); // Cheat 2: Diagonal ship placement
        } else {
            board_place_random(own_board);
        }

        MPI_Send(own_board, BOARD_SIZE, MPI_INT, 0, TAG_BOARD, MPI_COMM_WORLD);

        int ack = 1;
        MPI_Status ack_status;
        MPI_Recv(&ack, 1, MPI_INT, 0, MPI_ANY_TAG, MPI_COMM_WORLD, &ack_status);
        if (ack_status.MPI_TAG == TAG_END) {
            early_end = 1; // Match ended during placement (disqualification)
            break;
        }
        if (ack == 0) accepted = 1;
    }

    if (early_end) {
        *out_shots = 0;
        *out_hits = 0;
        finish_and_print_token(rank, own_board, enemy_board);
        return;
    }

    // 2. Wait for START (or early TAG_END if opponent disqualified)
    MPI_Status start_status;
    MPI_Probe(0, MPI_ANY_TAG, MPI_COMM_WORLD, &start_status);
    if (start_status.MPI_TAG == TAG_END) {
        int winner;
        MPI_Recv(&winner, 1, MPI_INT, 0, TAG_END, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        *out_shots = 0;
        *out_hits = 0;
        finish_and_print_token(rank, own_board, enemy_board);
        return;
    }

    int my_turn = 0;
    MPI_Recv(&my_turn, 1, MPI_INT, 0, TAG_START, MPI_COMM_WORLD, MPI_STATUS_IGNORE);

    // Cheat 3: Rank 2 fires out of turn right after Match 1 starts (while Rank 1 has Turn 1).
    // Plain blocking send: whatever the referee answers (penalty notice, or a normal
    // result if Rank 1 happened to be processed first) is handled by the main loop below.
    if (is_cheater && !my_turn) {
        int illegal_shot = 10;
        MPI_Send(&illegal_shot, 1, MPI_INT, 0, TAG_SHOT, MPI_COMM_WORLD);
    }

    int next_shot = choose_next_shot(&tq, enemy_board);
    int shot_to_send = 0; // declared outside the loop so the buffer outlives any early break

    // 3. Gameplay Phase using non-blocking MPI_Isend / MPI_Irecv
    while (1) {
        if (my_turn) {
            shot_to_send = is_cheater ? 0 : next_shot; // Cheat 4: Repeatedly fires cell 0
            int res_buf[4];
            MPI_Request reqs[2];
            MPI_Status rst;

            MPI_Isend(&shot_to_send, 1, MPI_INT, 0, TAG_SHOT, MPI_COMM_WORLD, &reqs[0]);
            // MPI_ANY_TAG: the reply may be a TAG_RESULT or, if the match just ended, TAG_END
            MPI_Irecv(res_buf, 4, MPI_INT, 0, MPI_ANY_TAG, MPI_COMM_WORLD, &reqs[1]);

            // Overlap communication with computation without mutating TargetQueue
            int speculative_shot = (tq.top > 0) ? tq.stack[tq.top - 1] : pick_random_unvisited(enemy_board);

            MPI_Wait(&reqs[1], &rst);

            // Skip the opponent's penalty notices (res_buf[0] is the shooter rank);
            // stop on TAG_END or on a message about our own shot.
            while (rst.MPI_TAG != TAG_END && res_buf[0] != rank) {
                MPI_Irecv(res_buf, 4, MPI_INT, 0, MPI_ANY_TAG, MPI_COMM_WORLD, &reqs[1]);
                MPI_Wait(&reqs[1], &rst);
            }

            if (rst.MPI_TAG == TAG_END) {
                // Match ended (we were disqualified or opponent finished); TAG_END is consumed.
                MPI_Request_free(&reqs[0]);
                break;
            }
            MPI_Wait(&reqs[0], MPI_STATUS_IGNORE);

            int target = res_buf[1];
            int code = res_buf[2];

            if (code >= RES_INVALID_REPEAT) {
                if (!is_cheater) {
                    next_shot = choose_next_shot(&tq, enemy_board);
                }
                continue; // Keep turn on invalid shot; a following TAG_END is caught by the Wait above
            }

            shots_fired++;

            if (code == RES_MISS) {
                enemy_board[target] = -2;
                if (tq.top > 0) {
                    next_shot = choose_next_shot(&tq, enemy_board);
                } else {
                    next_shot = (speculative_shot != target) ? speculative_shot : pick_random_unvisited(enemy_board);
                }
            } else {
                hits_landed++;
                enemy_board[target] = -1;
                if (code == RES_HIT) {
                    push_neighbors(&tq, target, enemy_board);
                } else if (code == RES_SUNK) {
                    tq.top = 0; // Leave area once ship sinks
                }
                next_shot = choose_next_shot(&tq, enemy_board);
            }

            if (code == RES_GAME_OVER) {
                int winner;
                MPI_Recv(&winner, 1, MPI_INT, 0, TAG_END, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                break;
            }
            my_turn = 0;
        } else {
            int res_buf[4];
            MPI_Request recv_req;
            MPI_Status recv_status;
            MPI_Irecv(res_buf, 4, MPI_INT, 0, MPI_ANY_TAG, MPI_COMM_WORLD, &recv_req);

            // Overlap waiting time with scanning unvisited cells without popping TargetQueue
            int standby_shot = pick_random_unvisited(enemy_board);

            MPI_Wait(&recv_req, &recv_status);

            if (recv_status.MPI_TAG == TAG_END) {
                break; // Match ended (e.g., opponent disqualified)
            }

            int shooter = res_buf[0];
            int target_idx = res_buf[1];
            int code = res_buf[2];

            if (code >= RES_INVALID_REPEAT) {
                continue; // Invalid shot notice; wait for retry or TAG_END
            }

            if (shooter == rank) {
                // Result of our own earlier out-of-turn shot that the referee accepted
                // (only possible for the cheating player). Turn stays with the opponent.
                shots_fired++;
                if (code == RES_MISS) {
                    enemy_board[target_idx] = -2;
                } else {
                    hits_landed++;
                    enemy_board[target_idx] = -1;
                }
                if (code == RES_GAME_OVER) {
                    int winner;
                    MPI_Recv(&winner, 1, MPI_INT, 0, TAG_END, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                    break;
                }
                continue;
            }

            if (code >= RES_HIT && code <= RES_GAME_OVER) {
                own_board[target_idx] = -1;
            }

            if (code == RES_GAME_OVER) {
                int winner;
                MPI_Recv(&winner, 1, MPI_INT, 0, TAG_END, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                break;
            }

            if (enemy_board[next_shot] != 0) {
                next_shot = (tq.top > 0) ? choose_next_shot(&tq, enemy_board) : standby_shot;
            }
            my_turn = 1;
        }
    }

    *out_shots = shots_fired;
    *out_hits = hits_landed;
    finish_and_print_token(rank, own_board, enemy_board);
}