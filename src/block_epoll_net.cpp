#include "block_epoll_net.h"
#include <netinet/tcp.h>
#include <new>


Block_Epoll_Net::~Block_Epoll_Net()
{
    if (m_listenEv)
    {
        m_listenEv->eventdel();
        delete m_listenEv;
        m_listenEv = NULL;
    }
    if (m_listenfd >= 0)
    {
        close(m_listenfd);
        m_listenfd = -1;
    }
    if (m_epoll_fd >= 0)
    {
        close(m_epoll_fd);
        m_epoll_fd = -1;
    }
    if (m_threadpool)
    {
        delete m_threadpool;
        m_threadpool = NULL;
    }
}

bool Block_Epoll_Net::InitNet(int port, void (*recv_callback)(int, char *, int), void (*close_callback)(int))
{
    m_recv_callback = recv_callback;
    m_close_callback = close_callback;
    if (!InitThreadPool())
    {
        return false;
    }

    int flags = 1;
    int ret = 0;

    // create a tcp socket
    m_listenfd = socket(AF_INET, SOCK_STREAM, 0);
    if (m_listenfd == -1)
    {
        perror("create socket error");
        return false;
    }

    // set REUSEADDR
    ret = setsockopt(m_listenfd, SOL_SOCKET, SO_REUSEADDR, (char *)&flags, sizeof(flags));
    if (ret == -1)
    {
        perror("setsockopt error");
        close(m_listenfd);
        m_listenfd = -1;
        return false;
    }

    // 监听套接字 m_listenfd 采用 LT 非阻塞模式
    setNonBlockFd(m_listenfd);

    struct sockaddr_in local_addr;
    bzero(&local_addr, sizeof(sockaddr_in));
    local_addr.sin_family = AF_INET;
    local_addr.sin_port = htons(port);
    local_addr.sin_addr.s_addr = INADDR_ANY;

    // bind addr
    ret = bind(m_listenfd, (struct sockaddr *)&local_addr, sizeof(struct sockaddr_in));
    if (ret == -1)
    {
        perror("bind error");
        close(m_listenfd);
        m_listenfd = -1;
        return false;
    }

    if (listen(m_listenfd, _DEF_LISTEN) == -1)
    {
        perror("listen error");
        close(m_listenfd);
        m_listenfd = -1;
        return false;
    }

    // create epoll
    m_epoll_fd = epoll_create(MAX_EVENTS);
    if (m_epoll_fd == -1)
    {
        perror("epoll_create error");
        close(m_listenfd);
        m_listenfd = -1;
        return false;
    }

    m_listenEv = new myevent_s(this);
    m_listenEv->eventset(m_listenfd, m_epoll_fd);
    // 将监听套接字添加到 epoll 中，模式 LT 非阻塞
    m_listenEv->eventadd(EPOLLIN);

    return true;
}

bool Block_Epoll_Net::InitThreadPool()
{
    m_threadpool = new thread_pool;

    // 创建拥有 10 个线程的线程池，最大线程数 200，环形队列最大值 50000
    if ((m_threadpool->Pool_create(200, 10, 50000)) == false)
    {
        perror("Create Thread_Pool Failed:");
        delete m_threadpool;
        m_threadpool = NULL;
        return false;
    }

    return true;
}

void Block_Epoll_Net::EventLoop()
{
    printf("EventLoop:server running\n");
    int i = 0;
    while (1)
    {
        /* 等待事件发生 */
        int nfd = epoll_wait(m_epoll_fd, events, MAX_EVENTS + 1, 1000);
        if (nfd < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            perror("epoll_wait error");
            continue;
        }
        for (i = 0; i < nfd; i++)
        {
            struct myevent_s *ev = (struct myevent_s *)events[i].data.ptr;
            if (!ev)
            {
                continue;
            }
            int fd = ev->fd;
            if (events[i].events & (EPOLLIN | EPOLLERR | EPOLLHUP))
            {
                if (fd == m_listenfd)
                    accept_event();
                else
                    recv_event(ev);
            }
            if (events[i].events & EPOLLOUT)
            {
                epollout_event(ev);
            }
        }
    }
}

void Block_Epoll_Net::accept_event()
{
    struct sockaddr_in caddr;
    socklen_t len = sizeof(caddr);
    int clientfd;
    if ((clientfd = accept(m_listenfd, (struct sockaddr *)&caddr, &len)) == -1)
    {
        if (errno != EAGAIN && errno != EINTR)
        {
            printf("%s: accept, %s\n", __func__, strerror(errno));
        }
        return;
    }

    // 设置接收缓冲区大小
    setRecvBufSize(clientfd);
    // 设置发送缓冲区大小
    setSendBufSize(clientfd);
    // 设置无延迟
    setNoDelay(clientfd);

    myevent_s *clientEv = new myevent_s(this);
    clientEv->eventset(clientfd, m_epoll_fd);
    // 使用 EPOLLONESHOT 避免同一套接字在多线程下并发读取
    clientEv->eventadd(EPOLLIN | EPOLLONESHOT);

    m_mapSockfdToEvent.insert(clientfd, clientEv);

    printf("new connect [%s:%d][fd:%d][time:%ld]\n",
           inet_ntoa(caddr.sin_addr), ntohs(caddr.sin_port), clientfd, time(NULL));
    return;
}

void Block_Epoll_Net::recv_event(myevent_s *ev)
{
    m_threadpool->Producer_add(recv_task, (void*)ev);
}

bool Block_Epoll_Net::recvAll(int fd, char *buf, int totalLen)
{
    int offset = 0;
    while (offset < totalLen)
    {
        ssize_t n = recv(fd, buf + offset, totalLen - offset, 0);
        if (n > 0)
        {
            offset += (int)n;
        }
        else if (n < 0 && errno == EINTR)
        {
            continue;
        }
        else
        {
            return false;
        }
    }
    return true;
}

void* Block_Epoll_Net::recv_task(void* arg)
{
    myevent_s *ev = (myevent_s*)arg;
    Block_Epoll_Net *pthis = ev->pNet;

    int nPackSize = 0;
    char *pSzBuf = NULL;
    do
    {
        // 循环读满 4 字节包头，避免包头拆包
        if (!recvAll(ev->fd, (char*)&nPackSize, (int)sizeof(nPackSize)))
        {
            break;
        }

        // 校验包长合法性，防止扫描器或异常数据包导致超大分配/OOM 崩溃
        if (nPackSize < (int)sizeof(PackType) || nPackSize > _DEF_MAX_PACK_SIZE)
        {
            printf("invalid pack size [%d] from fd=%d, closing connection\n", nPackSize, ev->fd);
            break;
        }

        pSzBuf = new (std::nothrow) char[nPackSize];
        if (!pSzBuf)
        {
            printf("alloc buffer failed [%d] from fd=%d\n", nPackSize, ev->fd);
            break;
        }

        // 循环读满整个包体；中途断连时释放内存并直接断开，不再投递残缺数据
        if (!recvAll(ev->fd, pSzBuf, nPackSize))
        {
            delete[] pSzBuf;
            pSzBuf = NULL;
            break;
        }

        // 接收和处理分离，投递到线程池其他线程处理
        DataBuffer *buffer = new DataBuffer(ev->pNet, ev->fd, pSzBuf, nPackSize);
        if (pthis->m_threadpool->Producer_add(Buffer_Deal, (void*)buffer) != 0)
        {
            delete[] pSzBuf;
            delete buffer;
            break;
        }

        // 这次接收完要重新注册 EPOLLONESHOT 事件
        ev->eventadd(ev->events);
        return NULL;

    } while (0);

    // 统一处理断开连接与资源回收
    int closedFd = ev->fd;
    ev->eventdel();
    close(closedFd);
    pthis->m_mapSockfdToEvent.erase(closedFd);
    delete ev;

    printf("client disconnect [fd:%d]\n", closedFd);

    // 通知上层业务清理在线用户和房间占位
    if (pthis->m_close_callback)
    {
        pthis->m_close_callback(closedFd);
    }
    return NULL;
}

void * Block_Epoll_Net::Buffer_Deal(void * arg)
{
    DataBuffer *buffer = (DataBuffer *)arg;
    if (!buffer)
    {
        return NULL;
    }

    if (buffer->pNet && buffer->pNet->m_recv_callback)
    {
        buffer->pNet->m_recv_callback(buffer->sockfd, buffer->buf, buffer->nlen);
    }

    if (buffer->buf != NULL)
    {
        delete[] buffer->buf;
        buffer->buf = NULL;
    }
    delete buffer;
    return NULL;
}

void Block_Epoll_Net::epollout_event(myevent_s *ev)
{
    (void)ev;
    // epoll LT 阻塞发送模式，不监听 EPOLLOUT 事件
}

int Block_Epoll_Net::SendData(int fd, char *szbuf, int nlen)
{
    if (fd <= 0 || szbuf == NULL || nlen <= 0)
    {
        return -1;
    }

    // 发送不可分割，避免多线程并发写穿插：先 4 字节包长，再数据包体
    int nPackSize = nlen + (int)sizeof(int);
    vector<char> vecbuf(nPackSize, 0);

    char *buf = vecbuf.data();
    *(int*)buf = nlen;
    memcpy(buf + sizeof(int), szbuf, nlen);

    int totalSent = 0;
    while (totalSent < nPackSize)
    {
        // 使用 MSG_NOSIGNAL 避免对端断开时触发 SIGPIPE
        ssize_t res = send(fd, buf + totalSent, nPackSize - totalSent, MSG_NOSIGNAL);
        if (res > 0)
        {
            totalSent += (int)res;
        }
        else if (res < 0 && errno == EINTR)
        {
            continue;
        }
        else
        {
            return -1;
        }
    }

    return totalSent;
}

void Block_Epoll_Net::setNonBlockFd(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1)
    {
        perror("setNonBlockFd F_GETFL fail:");
        return;
    }
    int ret = fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    if (ret == -1)
    {
        perror("setNonBlockFd fail:");
    }
}

void Block_Epoll_Net::setRecvBufSize(int fd)
{
    int nRecvBuf = 256 * 1024; // 256 KB
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, (const char*)&nRecvBuf, sizeof(int));
}

void Block_Epoll_Net::setSendBufSize(int fd)
{
    int nSendBuf = 128 * 1024; // 128 KB
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, (const char*)&nSendBuf, sizeof(int));
}

void Block_Epoll_Net::setNoDelay(int fd)
{
    int value = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (char *)&value, sizeof(int));
}
