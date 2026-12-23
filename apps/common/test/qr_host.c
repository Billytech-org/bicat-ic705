/* host: print the QR matrix of argv[1] as rows of 0/1 (qr_test.py) */
#include <stdio.h>
#include "../qr.h"
int main(int argc, char **argv)
{
    static uint8_t m[QR_MAX * QR_MAX];
    int n = qr_encode(argc > 1 ? argv[1] : "https://billytech.org/ham/icom/ic705/nixie", m);
    for (int y = 0; y < n; y++) { for (int x = 0; x < n; x++) putchar('0' + m[y * QR_MAX + x]); putchar('\n'); }
    return n ? 0 : 1;
}
