#include "board.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void board_clear(int board[BOARD_SIZE]) {
    memset(board, 0, sizeof(int) * BOARD_SIZE);
}

void board_place_random(int board[BOARD_SIZE]) {
    board_clear(board);

    for (int s = 0; s < NUM_SHIPS; s++) {
        int ship_id = s + 1;
        int len = SHIP_LENGTHS[s];
        int placed = 0;

        while (!placed) {
            int horizontal = rand() % 2;
            int row = rand() % BOARD_DIM;
            int col = rand() % BOARD_DIM;

            // Prevent row-wrapping and out-of-bounds placement
            if (horizontal && (col + len > BOARD_DIM)) continue;
            if (!horizontal && (row + len > BOARD_DIM)) continue;

            // Check overlap
            int overlap = 0;
            for (int k = 0; k < len; k++) {
                int r = row + (horizontal ? 0 : k);
                int c = col + (horizontal ? k : 0);
                if (board[to_index(r, c)] != 0) {
                    overlap = 1;
                    break;
                }
            }

            if (!overlap) {
                for (int k = 0; k < len; k++) {
                    int r = row + (horizontal ? 0 : k);
                    int c = col + (horizontal ? k : 0);
                    board[to_index(r, c)] = ship_id;
                }
                placed = 1;
            }
        }
    }
}

// Returns 1 if valid, 0 if invalid
int board_validate(const int board[BOARD_SIZE]) {
    int total_cells = 0;
    int counts[NUM_SHIPS + 1] = {0};
    int min_r[NUM_SHIPS + 1], max_r[NUM_SHIPS + 1];
    int min_c[NUM_SHIPS + 1], max_c[NUM_SHIPS + 1];

    for (int i = 1; i <= NUM_SHIPS; i++) {
        min_r[i] = BOARD_DIM;
        max_r[i] = -1;
        min_c[i] = BOARD_DIM;
        max_c[i] = -1;
    }

    for (int idx = 0; idx < BOARD_SIZE; idx++) {
        int val = board[idx];
        if (val == 0) continue;
        if (val < 1 || val > NUM_SHIPS) return 0; // Invalid ship ID

        int r = to_row(idx);
        int c = to_col(idx);

        counts[val]++;
        total_cells++;

        if (r < min_r[val]) min_r[val] = r;
        if (r > max_r[val]) max_r[val] = r;
        if (c < min_c[val]) min_c[val] = c;
        if (c > max_c[val]) max_c[val] = c;
    }

    if (total_cells != TOTAL_SHIP_CELLS) return 0;

    // Verify each ship ID 1..12 has exact length and forms a contiguous straight line
    for (int id = 1; id <= NUM_SHIPS; id++) {
        int expected_len = SHIP_LENGTHS[id - 1];
        if (counts[id] != expected_len) return 0;

        int same_row = (min_r[id] == max_r[id]) && ((max_c[id] - min_c[id] + 1) == expected_len);
        int same_col = (min_c[id] == max_c[id]) && ((max_r[id] - min_r[id] + 1) == expected_len);

        if (!same_row && !same_col) return 0; // Diagonal, disconnected, or wrapped across rows
    }

    return 1;
}

void board_print(const char *label, const int own_board[BOARD_SIZE], const int enemy_board[BOARD_SIZE]) {
    printf("\n=== %s ===\n", label);
    printf("   OWN BOARD (15x15)                  ENEMY TRACKER (15x15)\n");
    for (int r = 0; r < BOARD_DIM; r++) {
        printf("%2d ", r);
        for (int c = 0; c < BOARD_DIM; c++) {
            int v = own_board[to_index(r, c)];
            if (v == 0) printf(". ");
            else if (v == -1) printf("X ");
            else printf("%X ", v); // Hex 1..C for ship IDs 1..12
        }
        printf("   %2d ", r);
        for (int c = 0; c < BOARD_DIM; c++) {
            int v = enemy_board[to_index(r, c)];
            if (v == 0) printf(". ");
            else if (v == -2) printf("o "); // Miss
            else printf("X ");               // Hit
        }
        printf("\n");
    }
    fflush(stdout);
}