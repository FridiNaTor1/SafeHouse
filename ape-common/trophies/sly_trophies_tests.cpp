// ctest sly-trophies: sly_trophies.cpp's SelfTest. A second argument: a folder for pictures of the message (.pam).
#include "sly_trophies.h"

int main(int argc, char** argv) {
    return cane::trophies::SelfTest(argc > 1 ? argv[1] : "sly-trophy-tests-scratch", argc > 2 ? argv[2] : "") ? 0 : 1;
}
