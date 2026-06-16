#include <stdio.h>

int c_add(int left, int right) {
    return left + right;
}

void c_print_sum(int left, int right) {
    printf("c_add(%d, %d) = %d\n", left, right, c_add(left, right));
}
