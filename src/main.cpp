#include <TCPKernel.h>


int main(int argc, char *argv[])
{
    // 忽略 SIGPIPE，防止向已断开的客户端 send 时导致进程被杀死
    signal(SIGPIPE, SIG_IGN);

    int port = _DEF_PORT;
    if (argc >= 2)
    {
        port = atoi(argv[1]);
        if (port <= 0 || port > 65535)
        {
            fprintf(stderr, "Invalid port: %s\n", argv[1]);
            return -1;
        }
    }

    TcpKernel *pKernel = TcpKernel::GetInstance();

    // 开启服务 给定端口, 可以使用输入的port
    if (!pKernel->Open(port))
    {
        fprintf(stderr, "Server Open failed on port %d, exit.\n", port);
        return -1;
    }

    cout << "port:" << port << endl;
    // 事件循环 : 循环监听事件
    pKernel->EventLoop();

    pKernel->Close();

    return 0;
}
