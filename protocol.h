#ifndef PROTOCOL_H
#define PROTOCOL_H

#define BOARD_DIM 15
#define BOARD_SIZE 225
#define NUM_SHIPS 12
#define TOTAL_SHIP_CELLS 41
#define MAX_INVALID_ATTEMPTS 3
#define PRINT_INTERVAL 50

// MPI Message Tags
typedef enum {
    TAG_BOARD = 1,
    TAG_BOARD_ACK = 2,
    TAG_START = 3,
    TAG_SHOT = 4,
    TAG_RESULT = 5,
    TAG_END = 6,
    TAG_PRINT_TOKEN = 7
} MsgTag;

// Result Codes for TAG_RESULT payload: [shooter_rank, index, result_code, ships_remaining]
typedef enum {
    RES_MISS = 0,
    RES_HIT = 1,
    RES_SUNK = 2,
    RES_GAME_OVER = 3,
    RES_INVALID_REPEAT = 4,
    RES_INVALID_TURN = 5,
    RES_INVALID_RANGE = 6
} ResultCode;

// Ship lengths for Ship IDs 1..12
static const int SHIP_LENGTHS[NUM_SHIPS] = {
    6,          // Ship 1: Carrier
    5, 5,       // Ships 2-3: Cruisers
    4, 4,       // Ships 4-5: Battleships
    3, 3, 3,    // Ships 6-8: Submarines
    2, 2, 2, 2  // Ships 9-12: Patrol boats
};

// Mandatory 1D <-> 2D index conversion (2D arrays are forbidden)
static inline int to_index(int row, int col) {
    return row * BOARD_DIM + col;
}

static inline int to_row(int idx) {
    return idx / BOARD_DIM;
}

static inline int to_col(int idx) {
    return idx % BOARD_DIM;
}

#endif