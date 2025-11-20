#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sqlite3.h>
#include <signal.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define DATABASE "my.db"
#define N  16

enum CMD{
    R=1,
    L,
    Q,
    H
};

typedef struct sockaddr SA;

typedef struct
{
    int type;
    char name[N];
    char data[256];   // pass or word
} MSG;

static sqlite3 *db;//sqlite3数据库指针/句柄

/**
 * @brief 服务器处理注册
 * 得到用户输入用户名和密码并拼接sql语句
 * 执行sql语句
 * 封装执行结果并回发客户端
 */
void do_register(int connfd, MSG *pbuf)
{
    char sqlstr[512] = {0};
    char *errmsg;
    sprintf(sqlstr, "insert into usr values('%s','%s')", pbuf->name, pbuf->data);
    //执行sql语句
    if(sqlite3_exec(db, sqlstr, NULL, NULL, &errmsg) != SQLITE_OK){
        sprintf(pbuf->data, "用户%s 已经存在了\n", pbuf->name);
        sqlite3_free(errmsg);
    }else{
        strcpy(pbuf->data, "OK");
    }

    send(connfd, pbuf, sizeof(MSG), 0);//信息回调

}

/**
 * @brief 服务器处理登录
 * 得到用户输入用户名和密码并拼接sql语句
 * 执行sql语句
 * 封装执行结果并回发客户端
 */
void do_login(int connfd, MSG *pbuf)
{
    char sqlstr[512] = {0};
    char *errmsg;
    char **result = NULL;
    int nrow, ncolumn;
    sprintf(sqlstr, "select * from usr where name = '%s' and pass = '%s'", pbuf->name, pbuf->data);

    if(sqlite3_get_table(db, sqlstr, &result, &nrow, &ncolumn, &errmsg) != SQLITE_OK){
        sprintf(pbuf->data, "用户%s 登录失败\n", pbuf->name);
        sqlite3_free(errmsg);
        sqlite3_free_table(result);
    }
    if(nrow == 0){
        //无匹配记录
        strcpy(pbuf->data, "用户名或密码错误\n");
    }else{
        strncpy(pbuf->data, "OK", 256);
    }

    send(connfd, pbuf, sizeof(MSG), 0);//信息回调
    sqlite3_free_table(result);
}

/**
 * @brief 查询单词释义
 * @return 查询成功返回1 失败返回0
 */
int do_searchword(int connfd, MSG *pbuf)
{
    FILE *fp;
    //存储词典文件每行内容
    char temp[300];
    char *p;

    //查询单词长度
    int len = strlen(pbuf->data);

    if((fp = fopen("dict.txt", "r")) == NULL){
        strcpy(pbuf->data, "词典文件打开失败\n");
        send(connfd, pbuf, sizeof(MSG), 0);//信息回调
        return 0;
    }

    while(fgets(temp, 300, fp) != NULL){
        int result = strncmp(pbuf->data, temp, len);
        if(result == 0 && temp[len] == ' '){
            p = temp + len;
            while(*p == ' ')p++;//跳过空格
            //复制解释
            strcpy(pbuf->data, temp);
            fclose(fp);
            return 1;//找到单词
        }
    }
    strcpy(pbuf->data, "未找到该单词\n");
    fclose(fp);
    return 0;//未找到单词
}

/**
 * @brief 返回当前的时间，存到date中
 * @return 
 */
void get_date(char *date)
{
    time_t t;
    struct tm *tp;

    time(&t);//获取当前时间

    tp = localtime(&t);//将当前时间转化为本地时间
    //格式化为YYYY-MM-DD HH:MM:SS
    sprintf(date, "%d-%02d-%02d %02d:%02d:%02d", tp->tm_year+1900,
            tp->tm_mon+1, tp->tm_mday, tp->tm_hour, tp->tm_min, tp->tm_sec);
    
    strftime(date, 64, "%Y-%m-%d %H:%M:%S", tp);

    return;
}

/**
 * @brief 服务器处理查询
 * 查询单词释义
 * 把本次查询添加到查询历史中
 */
void do_query(int connfd, MSG *pbuf)
{
    char sqlstr[1024], *errmsg;
    char date[128], word[128];
    int found = 0;

    //保存原始单词
    strcpy(word, pbuf->data);

    //进行查询处理
    found = do_searchword(connfd, pbuf);

    if(found == 1){
        //找到单词
        //保存历史
        //获取时间
        get_date(date);
        sprintf(sqlstr, "insert into record values('%s','%s','%s')", pbuf->name,date,word);

        //执行sql语句
        if(sqlite3_exec(db, sqlstr,NULL,NULL, &errmsg) != SQLITE_OK){
            sprintf(pbuf->data, "查询历史添加失败\n");
            sqlite3_free(errmsg);
        }
    }
    //发送查询结果
    send(connfd, pbuf, sizeof(MSG), 0);//信息回调
}

//历史记录回调函数
int histroy_callback(void *arg, int f_num, char **f_value, char **f_name)
{
    int connectfd = *(int *)arg;//获取连接套接字
    
    MSG pbuf;
    sprintf(pbuf.data, "%s:%s\n", f_value[1], f_value[2]);
    //发送查询结果
    send(connectfd, &pbuf, sizeof(pbuf), 0);//信息回调
    return 0;
}


/**
 * @brief 查询历史处理
 * 根据用户名来查找查询历史，并将结果返回给客户端
 * 执行sql语句
 * 封装执行结果并回发客户端
 */
void do_history(int connfd, MSG *pbuf)
{
    char sqlstr[128], *errmsg;

    sprintf(sqlstr,"select * from record where name = '%s'", pbuf->name);

    if(sqlite3_exec(db,sqlstr,histroy_callback,(void *)&connfd,&errmsg) != SQLITE_OK){
        sprintf(pbuf->data, "查询历史失败\n");
        sqlite3_free(errmsg);
    }

    strcpy(pbuf->data, "**OVER**");//结束标志
    send(connfd, pbuf, sizeof(MSG), 0);//发送结束标记
    return;
}

/**
 * @brief do_client 处理客户端请求
 * @param connfd 客户端fd
 * @param db 数据库句柄
 */
void do_client(int connfd)
{
    MSG buf;
    while(recv(connfd, &buf, sizeof(buf), 0) > 0){
        switch (buf.type) {
        case R:
            printf("will reg\n");
            do_register(connfd, &buf);
            break;
        case L:
            printf("will login\n");
            do_login(connfd, &buf);
            break;
        case Q:
            printf("will query\n");
            do_query(connfd, &buf);
            break;
        case H:
            printf("will history\n");
            do_history(connfd, &buf);
            break;
        default:
            break;
        }
    }
    close(connfd);
    exit(0);
}


int main(int argc, char *argv[])
{
    int listenfd, connfd;//监听套接字、连接套接字
    struct sockaddr_in myaddr;//服务器地址结构
    pid_t pid;//进程ID用于多进程
    MSG buf;
    char *errmsg;
    

    if (argc < 3)
    {
        printf("Usage : %s <ip> <port>\n", argv[0]);
        exit(-1);
    }

    //打开数据库
    if(sqlite3_open(DATABASE, &db) < 0){
        printf("fail to sqlite3_open : %s\n", sqlite3_errmsg(db));//不用perror，sqlite3属于第三方库
        return -1;
    }

    const char *create_usr_table = "CREATE TABLE IF NOT EXISTS usr(\
        name TEXT PRIMARY KEY NOT NULL, \
        pass TEXT NOT NULL);";
    const char *create_record_table = "CREATE TABLE IF NOT EXISTS record(\
        name TEXT NOT NULL, \
        date TEXT NOT NULL, \
        word TEXT NOT NULL);";
    //执行sql语句
    if(sqlite3_exec(db, create_usr_table, NULL, NULL, &errmsg) != SQLITE_OK){
        printf("fail to create table usr : %s\n", sqlite3_errmsg(db));
        sqlite3_free(errmsg);
        return -1;
    }
    if(sqlite3_exec(db, create_record_table, NULL, NULL, &errmsg) != SQLITE_OK){
        printf("fail to create table record : %s\n", sqlite3_errmsg(db));
        sqlite3_free(errmsg);
        return -1;
    }

    //创建服务器socket
    listenfd = socket(PF_INET, SOCK_STREAM, 0);
    if(listenfd < 0){
        perror("fail to socket");
        exit(-1);
    }
    bzero(&myaddr, sizeof(myaddr));//清空结构体
    myaddr.sin_family = PF_INET;
    myaddr.sin_port = htons(atoi(argv[2]));//端口号转换为网络字节序
    myaddr.sin_addr.s_addr = inet_addr(argv[1]);//IP地址转换为网络字节序
    if (bind(listenfd, (SA *)&myaddr, sizeof(myaddr)) < 0)
    {
        perror("fail to bind");
        exit(-1);
    }

    // XXX int listen(int sockfd, int backlog);
    if (listen(listenfd, 5) < 0)
    {
        perror("fail to listen");
        exit(-1);
    }

    //注册信号处理函数
    signal(SIGCHLD, SIG_IGN);

    //并发服务器模型
    while(1){
        if((connfd = accept(listenfd, NULL, NULL)) < 0){
            perror("fail to accept");
            exit(-1);
        }
        pid = fork();
        if(pid == -1){
            perror("fail to fork\n");
            exit(-1);
        }
        else if(pid == 0){ //子进程
            printf("a user comming\n");
            do_client(connfd);
        }else{  //父进程
            close(connfd);
        }
    }
}
