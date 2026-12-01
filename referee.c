#include "referee.h"
#include "protocol.h"
#include "board.h"
#include <mpi.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    int match_id;                // 1 or 2
    int p_rank[2];               // Match 1: [1, 2], Match 2: [3, 4]
    int boards[2][BOARD_SIZE];
    int fired[2][BOARD_SIZE];    // Tracks cells fired BY player i
    int remaining[2][NUM_SHIPS]; // Cells afloat per ship for player i
    int ships_afloat[2];
    int valid_board[2];
    int invalid_boards[2];
    int invalid_shots[2];
    int turn;                    // 0 or 1 (index into p_rank)
    int turn_number;
    int started;
    int finished;
    int winner_rank;
    char win_reason[64];
} MatchState;

static const char *ship_name(int ship_id) {
    if (ship_id == 1) return "Carrier";
    if (ship_id <= 3) return "Cruiser";
    if (ship_id <= 5) return "Battleship";
    if (ship_id <= 8) return "Submarine";
    return "Patrol boat";
}

static void init_match(MatchState *m, int match_id, int r0, int r1) {
    memset(m, 0, sizeof(MatchState));
    m->match_id = match_id;
    m->p_rank[0] = r0;
    m->p_rank[1] = r1;
    for (int p = 0; p < 2; p++) {
        m->ships_afloat[p] = NUM_SHIPS;
        for (int s = 0; s < NUM_SHIPS; s++) {
            m->remaining[p][s] = SHIP_LENGTHS[s];
        }
    }
}

static void print_match_snapshot(const MatchState *m) {
    char label[64];
    for (int p = 0; p < 2; p++) {
        int tracker[BOARD_SIZE] = {0};
        int opp = 1 - p;
        for (int i = 0; i < BOARD_SIZE; i++) {
            if (m->fired[p][i]) {
                tracker[i] = (m->boards[opp][i] == -1) ? -1 : -2;
            }
        }
        snprintf(label, sizeof(label), "Referee Snapshot | Match %d | Turn %d | Rank %d",
                 m->match_id, m->turn_number, m->p_rank[p]);
        board_print(label, m->boards[p], tracker);
    }
}

static void end_match(MatchState *m, int winner_rank, const char *reason) {
    if (m->finished) return;
    m->finished = 1;
    m->winner_rank = winner_rank;
    snprintf(m->win_reason, sizeof(m->win_reason), "%s", reason);
    MPI_Send(&winner_rank, 1, MPI_INT, m->p_rank[0], TAG_END, MPI_COMM_WORLD);
    MPI_Send(&winner_rank, 1, MPI_INT, m->p_rank[1], TAG_END, MPI_COMM_WORLD);
    printf("[Referee] >>> Match %d (%c-%c) FINISHED! Winner: Rank %d (%s) <<<\n",
           m->match_id,
           (m->match_id == 1 ? 'A' : 'C'),
           (m->match_id == 1 ? 'B' : 'D'),
           winner_rank, reason);
    fflush(stdout);
}

void run_referee(int num_matches) {
    MatchState matches[2];
    init_match(&matches[0], 1, 1, 2);
    if (num_matches == 2) {
        init_match(&matches[1], 2, 3, 4);
    }

    int finished_matches = 0;

    while (finished_matches < num_matches) {
        MPI_Status status;
        MPI_Probe(MPI_ANY_SOURCE, MPI_ANY_TAG, MPI_COMM_WORLD, &status);

        int src = status.MPI_SOURCE;
        int tag = status.MPI_TAG;
        int m_idx = (src <= 2) ? 0 : 1;
        int p_idx = (src % 2 == 1) ? 0 : 1;
        MatchState *m = &matches[m_idx];

        if (tag == TAG_BOARD) {
            int recv_board[BOARD_SIZE];
            MPI_Recv(recv_board, BOARD_SIZE, MPI_INT, src, TAG_BOARD, MPI_COMM_WORLD, MPI_STATUS_IGNORE);

            if (m->finished || m->valid_board[p_idx]) continue;

            if (board_validate(recv_board)) {
                memcpy(m->boards[p_idx], recv_board, sizeof(int) * BOARD_SIZE);
                m->valid_board[p_idx] = 1;
                int ack = 0;
                MPI_Send(&ack, 1, MPI_INT, src, TAG_BOARD_ACK, MPI_COMM_WORLD);

                if (m->valid_board[0] && m->valid_board[1] && !m->started) {
                    m->started = 1;
                    m->turn = 0;
                    int go = 1, wait = 0;
                    MPI_Send(&go, 1, MPI_INT, m->p_rank[0], TAG_START, MPI_COMM_WORLD);
                    MPI_Send(&wait, 1, MPI_INT, m->p_rank[1], TAG_START, MPI_COMM_WORLD);
                    printf("[Referee] Match %d started (Rank %d shoots first).\n", m->match_id, m->p_rank[0]);
                    fflush(stdout);
                }
            } else {
                m->invalid_boards[p_idx]++;
                int ack = 1;
                MPI_Send(&ack, 1, MPI_INT, src, TAG_BOARD_ACK, MPI_COMM_WORLD);
                printf("[Referee] Match %d | Rank %d submitted INVALID board [Strike %d/%d]\n",
                       m->match_id, src, m->invalid_boards[p_idx], MAX_INVALID_ATTEMPTS);
                fflush(stdout);

                if (m->invalid_boards[p_idx] >= MAX_INVALID_ATTEMPTS) {
                    end_match(m, m->p_rank[1 - p_idx], "Opponent disqualified: 3 invalid boards");
                    finished_matches++;
                }
            }
        } else if (tag == TAG_SHOT) {
            int shot_idx;
            MPI_Recv(&shot_idx, 1, MPI_INT, src, TAG_SHOT, MPI_COMM_WORLD, MPI_STATUS_IGNORE);

            if (m->finished) continue;

            int opp_idx = 1 - p_idx;
            int res_payload[4] = {src, shot_idx, RES_MISS, m->ships_afloat[opp_idx]};

            if (m->turn != p_idx) {
                res_payload[2] = RES_INVALID_TURN;
            } else if (shot_idx < 0 || shot_idx >= BOARD_SIZE) {
                res_payload[2] = RES_INVALID_RANGE;
            } else if (m->fired[p_idx][shot_idx]) {
                res_payload[2] = RES_INVALID_REPEAT;
            }

            if (res_payload[2] >= RES_INVALID_REPEAT) {
                m->invalid_shots[p_idx]++;
                const char *reason = (res_payload[2] == RES_INVALID_REPEAT) ? "REPEAT CELL" :
                                     (res_payload[2] == RES_INVALID_TURN)   ? "OUT OF TURN" : "OUT OF RANGE";
                printf("[Referee] Match %d | Rank %d INVALID SHOT (%s) at (%d,%d) [Strike %d/%d]\n",
                       m->match_id, src, reason, to_row(shot_idx), to_col(shot_idx),
                       m->invalid_shots[p_idx], MAX_INVALID_ATTEMPTS);
                fflush(stdout);

                MPI_Send(res_payload, 4, MPI_INT, m->p_rank[0], TAG_RESULT, MPI_COMM_WORLD);
                MPI_Send(res_payload, 4, MPI_INT, m->p_rank[1], TAG_RESULT, MPI_COMM_WORLD);

                if (m->invalid_shots[p_idx] >= MAX_INVALID_ATTEMPTS) {
                    end_match(m, m->p_rank[opp_idx], "Opponent disqualified: 3 invalid shots");
                    finished_matches++;
                }
                continue;
            }

            // Valid shot
            m->fired[p_idx][shot_idx] = 1;
            m->turn_number++;
            int cell = m->boards[opp_idx][shot_idx];
            int sunk_ship_id = 0;

            if (cell >= 1 && cell <= NUM_SHIPS) {
                m->boards[opp_idx][shot_idx] = -1;
                m->remaining[opp_idx][cell - 1]--;

                if (m->remaining[opp_idx][cell - 1] == 0) {
                    sunk_ship_id = cell;
                    m->ships_afloat[opp_idx]--;
                    res_payload[2] = (m->ships_afloat[opp_idx] == 0) ? RES_GAME_OVER : RES_SUNK;
                } else {
                    res_payload[2] = RES_HIT;
                }
            } else {
                res_payload[2] = RES_MISS;
            }

            res_payload[3] = m->ships_afloat[opp_idx];

            char p_labels = (m->match_id == 1) ? 'A' : 'C';
            printf("[Referee] Match %d (%c-%c) | Turn %d | Rank %d -> (%d,%d) : ",
                   m->match_id, p_labels, p_labels + 1, m->turn_number, src,
                   to_row(shot_idx), to_col(shot_idx));

            if (res_payload[2] == RES_MISS) printf("MISS\n");
            else if (res_payload[2] == RES_HIT) printf("HIT\n");
            else if (res_payload[2] == RES_SUNK) printf("HIT, %s sunk\n", ship_name(sunk_ship_id));
            else if (res_payload[2] == RES_GAME_OVER) printf("HIT, %s sunk - GAME OVER!\n", ship_name(sunk_ship_id));
            fflush(stdout);

            // Synchronized periodic board printing tied to the Referee
            if (m->turn_number % PRINT_INTERVAL == 0 && res_payload[2] != RES_GAME_OVER) {
                print_match_snapshot(m);
            }

            MPI_Send(res_payload, 4, MPI_INT, m->p_rank[0], TAG_RESULT, MPI_COMM_WORLD);
            MPI_Send(res_payload, 4, MPI_INT, m->p_rank[1], TAG_RESULT, MPI_COMM_WORLD);

            if (res_payload[2] == RES_GAME_OVER) {
                end_match(m, src, "All enemy ships sunk");
                finished_matches++;
            } else {
                m->turn = opp_idx;
            }
        }
    }

    printf("\n=== REFEREE MATCH SUMMARY ===\n");
    for (int i = 0; i < num_matches; i++) {
        printf("Match %d: Winner = Rank %d | Reason: %s | Invalid Boards: (%d, %d) | Invalid Shots: (%d, %d)\n",
               matches[i].match_id, matches[i].winner_rank, matches[i].win_reason,
               matches[i].invalid_boards[0], matches[i].invalid_boards[1],
               matches[i].invalid_shots[0], matches[i].invalid_shots[1]);
    }
    fflush(stdout);
}