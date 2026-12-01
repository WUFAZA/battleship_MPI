#ifndef BOARD_H
#define BOARD_H

#include "protocol.h"

void board_clear(int board[BOARD_SIZE]);
void board_place_random(int board[BOARD_SIZE]);
int  board_validate(const int board[BOARD_SIZE]);
void board_print(const char *label, const int own_board[BOARD_SIZE], const int enemy_board[BOARD_SIZE]);

#endif