#include<stdio.h>
#include<stdlib.h>
#include<unistd.h>
#include<string.h>
#include<sys/types.h>
#include<sys/socket.h>
#include<arpa/inet.h>
#include<netinet/in.h>

#define SERVER_PORT 8888
#define SERVER_IP "192.168.1.150"

int main(void) {
    struct sockaddr_in server_addr = {0};
    char buf[512];
    int sockfd;
    int ret;

    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (0 > sockfd) {
        perror("socket error");
        exit(EXIT_FAILURE);
    }

    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(SERVER_PORT);
    inet_pton(AF_INET, SERVER_IP, &server_addr.sin_addr);

    ret = connect(sockfd, (struct sockaddr*)&server_addr, sizeof(server_addr));
    if (0 > ret) {
        perror("connect error");
        close(sockfd);
        exit(EXIT_FAILURE);
    }

    printf("客户端连接成功...\n\n");

    for(;;){
        memset(buf, 0x0, sizeof(buf));

        printf("Please enter a string:");
        fgets(buf, sizeof(buf), stdin);

        ret = send(sockfd, buf, strlen(buf), 0);
        if (0 > ret) {
            perror("send error");
            close(sockfd);
            break;
        }

        if (0 == strncmp(buf, "exit", 4))
            break;

        memset(buf, 0x0, sizeof(buf));
        ret = recv(sockfd, buf, sizeof(buf) - 1, 0);
        if (0 == ret) {
            printf("服务器已断开连接\n");
            close(sockfd);
            break;
        } else if (ret < 0) {
            perror("recv error");
            close(sockfd);
            break;
        }
        printf("from server:%s", buf);
    }

    close(sockfd);
    exit(EXIT_SUCCESS);
}