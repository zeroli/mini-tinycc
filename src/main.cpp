// main.cpp —— 命令行驱动程序（对应 tcc 的 tcc.c）
#include <cstdio>

#include "version.h"

int main(int argc, char** argv) {
    (void)argv;
    if (argc < 2) {
        std::printf("%s\n用法: minitcc -run file.c\n", mtcc::versionString());
        return 0;
    }
    return 0;
}
