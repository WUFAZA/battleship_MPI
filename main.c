#ifdef _WIN32
#include <process.h>
#define GETPID() _getpid()
#else
#include <unistd.h>
#define GETPID() getpid()
#endif
#include <mpi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "protocol.h"
#include "referee.h"
#include "player.h"

int main(int argc, char **argv) {
    MPI_Init(&argc, &argv);

    int rank, size;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    if (size != 5 && size != 3) {
        if (rank == 0) {
            fprintf(stderr, "Error: Invalid process count (%d). Run with -np 5 (2 matches) or -np 3 (1 match).\n", size);
        }
        MPI_Finalize();
        return EXIT_FAILURE;
    }

    int cheat_mode = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--cheat") == 0) {
            cheat_mode = 1;
        }
    }

    if (rank == 0 && cheat_mode) {
        printf("[Referee] CHEAT TEST MODE ENABLED (Rank 2 will attempt invalid boards, out-of-turn shot, and repeat shots).\n");
        fflush(stdout);
    }

    unsigned int seed = (unsigned int)time(NULL) ^ ((unsigned int)GETPID() << 16) ^ ((unsigned int)(rank + 1) * 2654435761U);
    srand(seed);

    MPI_Barrier(MPI_COMM_WORLD);
    double t_start = MPI_Wtime();

    int my_stats[2] = {0, 0};
    double t_game = 0.0;

    if (rank == 0) {
        run_referee((size - 1) / 2);
        t_game = MPI_Wtime(); // end of game phase (before board printing and gather)

        // Coordinate sequential board printing across players 1..size-1 so stdout never interleaves
        for (int r = 1; r < size; r++) {
            int token = 1;
            MPI_Send(&token, 1, MPI_INT, r, TAG_PRINT_TOKEN, MPI_COMM_WORLD);
            MPI_Recv(&token, 1, MPI_INT, r, TAG_PRINT_TOKEN, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        }
    } else {
        run_player(rank, cheat_mode, &my_stats[0], &my_stats[1]);
    }

    int all_stats[10] = {0};
    MPI_Gather(my_stats, 2, MPI_INT, all_stats, 2, MPI_INT, 0, MPI_COMM_WORLD);

    double t_end = MPI_Wtime();

    if (rank == 0) {
        printf("\n=== FINAL COLLECTIVE STATISTICS (MPI_Gather) ===\n");
        for (int r = 1; r < size; r++) {
            int shots = all_stats[r * 2];
            int hits = all_stats[r * 2 + 1];
            double acc = (shots > 0) ? (100.0 * hits / shots) : 0.0;
            printf("Rank %d: %d shots | %d hits | %.1f%% accuracy\n", r, shots, hits, acc);
        }
        printf("Total Wall-Clock Time (%d match(es), %d processes): %.6f seconds\n",
               (size - 1) / 2, size, t_end - t_start);
        printf("Game-Phase Time (referee loop only, excludes final board printing and gather): %.6f seconds\n", t_game - t_start);
    }

    MPI_Finalize();
    return EXIT_SUCCESS;
}