#include <stdio.h>
#include <unistd.h>
#include <termios.h>
#include <fcntl.h>

#define W 40
#define H 16

struct termios orig_termios;

void restore_terminal(void) {
    tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
    printf("\033[?25h\033[2J\033[H"); // Вернуть курсор и очистить экран
}

void setup_terminal(void) {
    tcgetattr(STDIN_FILENO, &orig_termios);
    struct termios raw = orig_termios;
    raw.c_lflag &= ~(ICANON | ECHO); // Raw-режим: без буфера строк и эха
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    // Неблокирующий ввод
    int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    printf("\033[?25l\033[2J"); // Скрыть курсор
}

int main(void) {
    setup_terminal();
    int bx = W / 2, by = H / 2, dx = 1, dy = 1;
    int py = H / 2 - 2, score = 0;

    while (1) {
        char c;
        if (read(STDIN_FILENO, &c, 1) > 0) {
            if (c == 'q') break;
            if (c == 'w' && py > 1) py--;
            if (c == 's' && py < H - 4) py++;
        }

        bx += dx; by += dy;
        if (by <= 1 || by >= H - 2) dy = -dy;
        if (bx >= W - 2) dx = -dx;
        if (bx == 2 && by >= py && by < py + 4) { dx = -dx; score++; }
        if (bx <= 0) break; // Проигрыш

        printf("\033[H"); // Курсор в (0,0) без полной очистки (убирает мерцание)
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                if (y == 0 || y == H - 1) putchar('#');
                else if (x == bx && y == by) putchar('O');
                else if (x == 1 && y >= py && y < py + 4) putchar('|');
                else putchar(' ');
            }
            putchar('\n');
        }
        printf("Score: %d (W/S - move, Q - quit)\n", score);
        fflush(stdout);
        usleep(60000); // ~16 FPS
    }

    restore_terminal();
    printf("Game Over! Score: %d\n", score);
    return 0;
}
