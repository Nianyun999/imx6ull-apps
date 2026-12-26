#include<stdio.h>
#include<stdlib.h>
#include<unistd.h>
#include<string.h>
#include<sys/types.h>
#include<sys/socket.h>
#include<arpa/inet.h>
#include<netinet/in.h>

#define SERVER_PORT 8888

int main(void) {
    struct sockaddr_in server_addr = {0};
    struct sockaddr_in client_addr = {0};
    char ip_str[20] = {0};
    int sockfd, connfd;
    int addrlen = sizeof(client_addr);
    char recvbuf[512];
    int ret;

    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (0 > sockfd) {
        perror("socket error");
        exit(EXIT_FAILURE);
    }

    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    server_addr.sin_port = htons(SERVER_PORT);

    ret = bind(sockfd, (struct sockaddr*)&server_addr, sizeof(server_addr));
    if (0 > ret) {
        perror("bind error");
        close(sockfd);
        exit(EXIT_FAILURE);
    }

    ret = listen(sockfd, 50);
    if (0 > ret) {
        perror("listen error");
        close(sockfd);
        exit(EXIT_FAILURE);
    }

    connfd = accept(sockfd, (struct sockaddr*)&client_addr, &addrlen);
    if (0 > connfd) {
        perror("accept error");
        close(sockfd);
        exit(EXIT_FAILURE);
    } 

    printf("有客户端接入...\n");
    inet_ntop(AF_INET, &client_addr.sin_addr, ip_str, sizeof(ip_str));
    printf("客户端主机的IP地址为：%s\n", ip_str);
    printf("客户端进程的端口号是：%u\n", ntohs(client_addr.sin_port));

    for(;;) {
        memset(recvbuf, 0x0, sizeof(recvbuf));

        ret = recv(connfd, recvbuf, sizeof(recvbuf) - 1, 0);
        if (0 == ret) {
            printf("客户端已断开连接\n");
            close(connfd);
            break;
        } else if (ret < 0) {
            perror("recv error");
            close(connfd);
            break;
        }

        if( 0 == strncmp("exit", recvbuf, 4)) {
            printf("server exit...\n");
            close(connfd);
            break;
        }

        send(connfd, recvbuf, ret, 0);
    }

    close(sockfd);
    exit(EXIT_SUCCESS);
}