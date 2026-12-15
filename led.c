#include<stdio.h>
#include<stdlib.h>
#include<sys/types.h>
#include<sys/stat.h>
#include<fcntl.h>
#include<unistd.h>
#include<string.h>

#define LED_TRIGGER "/sys/class/leds/sys-led/trigger"
#define LED_BRIGHTNESS "/sys/class/leds/sys-led/brightness"
#define USAGE() fprintf(stderr, "usage:\n" \
                "    %s <on|off>\n"        \
                "    %s <trigger><type>\n", argv[0], argv[0])

int main (int argc, char *argv[]) {
    int fd1, fd2;

    if (2 > argc) {
        USAGE();
        exit(-1);
    }

    fd1 = open(LED_TRIGGER, O_RDWR);
    if (fd1 < 0) {
        perror("open error");
        exit(-1);
    }

    fd2 = open(LED_BRIGHTNESS, O_RDWR);
    if (fd2 < 0) {
        perror("open error");
        exit(-1);
    }

    if (!strcmp(argv[1], "on")) {
        if (4 != write(fd1, "none", 4)) perror("write trigger error");
        if (1 != write(fd2, "1", 1)) perror("write brightness error");
    }else if (!strcmp(argv[1], "off")) {
        if (4 != write(fd1, "none", 4)) perror("write trigger error");
        if (1 != write(fd2, "0", 1)) perror("write brightness error");
    }else if (!strcmp(argv[1], "trigger")) {
        if (3 != argc) {
            USAGE();
            exit(-1);
        }

        if (0 > write(fd1, argv[2], strlen(argv[2])))
            perror("write error");
    }
    else 
        USAGE();

    exit(0);
}