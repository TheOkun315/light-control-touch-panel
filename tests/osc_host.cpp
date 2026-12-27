// Prints the packet osc.h makes for each argument, as hex (compared with python-osc in test_panel.py).
#include <stdio.h>
#include "osc.h"  // the panel program's, found with -I
int main(int argc, char **argv) {
  for (int i = 1; i < argc; i++) {
    uint8_t out[256];
    size_t n = oscEncode(argv[i], strlen(argv[i]), out, sizeof out);
    for (size_t k = 0; k < n; k++) printf("%02x", out[k]);
    printf("\n");
  }
}
