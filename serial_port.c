#define _GNU_SOURCE
#include<stdio.h>
#include<stdlib.h>
#include<sys/types.h>
#include<sys/stat.h>
#include<fcntl.h>
#include<unistd.h>
#include<sys/ioctl.h>
#include<errno.h>
#include<string.h>
#include<signal.h>
#include<termios.h>

typedef struct uart_hardware_cfg {
    unsigned int baudrate;
    unsigned char dbit;
    char parity;
    unsigned char sbit;
} uart_cfg_t;

static struct termios old_cfg;
static int fd;

static int uart_init(const char *device) {
    fd = open(device, O_RDWR | O_NOCTTY);
    if (0 > fd) {
        fprintf(stderr, "open error:%s:%s", device, strerror(errno));
        return -1;
    }

    if (0 > tcgetattr(fd, &old_cfg)) {
        fprintf(stderr, "tcgetattr error:%s\n", strerror(errno));
        close(fd);
        return -1;
    }

    return 0;
}

static int uart_cfg(const uart_cfg_t*cfg) {
    struct termios new_cfg = {0};
    speed_t speed;

    cfmakeraw(&new_cfg);
    
    new_cfg.c_cflag |= CREAD;

    switch(cfg->baudrate) {
        case 1200: speed = B1200;
            break;
        case 1800: speed = B1800;
            break;
        case 2400: speed = B2400;
            break;
        case 4800: speed = B4800;
            break;
        case 9600: speed = B9600;
            break;
        case 19200: speed = B19200;
            break;
        case 38400: speed = B38400;
            break;
        case 57600: speed = B57600;
            break;
        case 115200: speed = B115200;
            break;
        case 230400: speed = B230400;
            break;
        case 460800: speed = B460800;
            break;
        case 500000: speed = B500000;
            break;
        default:
            speed = B115200;
            printf("default baud rate: 115200\n");
            break;
    }

    if (0 > cfsetspeed(&new_cfg, speed)) {
        fprintf(stderr, "cfsetspeed error:%s\n", strerror(errno));
        return -1;
    }

    new_cfg.c_cflag &= ~CSIZE;
    switch(cfg->dbit) {
        case 5:
            new_cfg.c_cflag |= CS5;
            break;
        case 6:
            new_cfg.c_cflag |= CS6;
            break;
        case 7:
            new_cfg.c_cflag |= CS7;
            break;
        case 8:
            new_cfg.c_cflag |= CS8;
            break;
        default: 
            new_cfg.c_cflag |= CS8;
            printf("default data bit size:8\n");
            break;
    }

    switch(cfg->parity) {
        case 'N':
            new_cfg.c_cflag &= ~PARENB;
            new_cfg.c_iflag &= ~INPCK;
            break;
        case 'O':
            new_cfg.c_cflag |= (PARODD|PARENB);
            new_cfg.c_iflag |= INPCK;
            break;
        case 'E':
            new_cfg.c_cflag |= (PARODD|PARENB);
            new_cfg.c_cflag &= ~PARODD;
            new_cfg.c_iflag |= INPCK;
            break;
        default:
            new_cfg.c_cflag &= ~PARENB;
            new_cfg.c_iflag &= ~INPCK;
            printf("default parity:N\n");
            break;
    }

    switch(cfg->sbit) {
        case 1:
            new_cfg.c_cflag &= ~CSTOPB;
            break;
        case 2:
            new_cfg.c_cflag |= CSTOPB;
            break;
        default:
            new_cfg.c_cflag &= ~CSTOPB;
            printf("default stop bit size: 1\n");
            break;
    }

    new_cfg.c_cc[VTIME] = 0;
    new_cfg.c_cc[VMIN] = 0;

    if (0 > tcflush(fd, TCIOFLUSH)) {
        fprintf(stderr, "tcflush error: %s\n", strerror(errno));
        return -1;
    }

    if (0 > tcsetattr(fd, TCSANOW, &new_cfg)) {
        fprintf(stderr, "tcsetattr error:%s\n", strerror(errno));
        return -1;
    }

    return 0;
}

static void show_help(const char*app) {
    printf("Usage:%s[option]\n"
        "\nnecessary option:\n"
        " --dev = DEVICE\n"
        " --type = TYPE\n"
        " --brate = SPEED\n"
        " --dbit = SIZE\n"
        " --parity = PARITY\n"
        " --sbit = SIZE\n"
        " --help\n");
}

static void io_handler(int sig, siginfo_t*info, void*context){
    unsigned char buf[10] = {0};
    int ret;
    int n;

    if (SIGRTMIN != sig)
        return;

    if (POLL_IN == info->si_code) {
        ret = read(fd, buf, 8);
        printf("[");
        for(n = 0; n < ret; n++) 
            printf("0x%hhx ", buf[n]);
        printf("]\n");
    }
}

static void async_io_init(void) {
    struct sigaction sigatn;
    int flag;

    flag = fcntl(fd, F_GETFL);
    flag |= O_ASYNC;
    fcntl(fd, F_SETFL, flag);

    fcntl(fd, F_SETOWN, getpid());

    fcntl(fd, F_SETSIG, SIGRTMIN);

    sigatn.sa_sigaction = io_handler;
    sigatn.sa_flags = SA_SIGINFO;
    sigemptyset(&sigatn.sa_mask);
    sigaction(SIGRTMIN, &sigatn, NULL);
}

int main(int argc, char*argv[]) {
    uart_cfg_t cfg = {0};
    char *device = NULL;
    int rw_flag = -1;
    unsigned char w_buf[10] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    int n;

    for (n = 0; n < argc; n++)
        if(!strncmp("--dev=", argv[n], 6))
           device = &argv[n][6];
        else if (!strncmp("--brate=", argv[n], 8))
           cfg.baudrate = atoi(&argv[n][8]);
        else if (!strncmp("--dbit=", argv[n], 7))
           cfg.dbit = atoi(&argv[n][7]);
        else if(!strncmp("--parity=", argv[n], 9))
           cfg.parity = argv[n][9];
        else if(!strncmp("--sbit=", argv[n], 7))
           cfg.sbit = atoi(&argv[n][7]);
        else if(!strncmp("--type=", argv[n], 7)) {
            if(!strcmp("read", &argv[n][7]))
                rw_flag = 0;
            else if(!strcmp("write", &argv[n][7]))
                rw_flag = 1;
        }
        else if(!strcmp("help", argv[n])) {
            show_help(argv[0]);
            exit(EXIT_SUCCESS);
        }


if (NULL == device || -1 == rw_flag) {
    fprintf(stderr, "Error:the device and read|write type must be set!\n");
    show_help(argv[0]);
    exit(EXIT_FAILURE);
}

if (uart_init(device))
   exit(EXIT_FAILURE);

if(uart_cfg(&cfg)) {
    tcsetattr(fd, TCSANOW, &old_cfg);
    close(fd);
    exit(EXIT_FAILURE);
}

switch(rw_flag) {
    case 0:
        async_io_init();
        for(;;)
            sleep(1);
        break;
    case 1:
        for(;;){
            write(fd, w_buf, 8);
            sleep(1);
        }
        break;
}

tcsetattr(fd, TCSANOW, &old_cfg);
close(fd);
exit(EXIT_SUCCESS);
}