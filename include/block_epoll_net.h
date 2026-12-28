#ifndef BLOCK_EPOLL_NET_H
#define BLOCK_EPOLL_NET_H

#include <stdlib.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include<iostream>
#include<vector>
#include<list>
#include<map>

#include"Thread_pool.h"

#define MAX_EVENTS 4096     ///< epoll最大事件数
using namespace  std;

//阻塞IO epoll

/**
 * @brief 阻塞IO的epoll网络处理类
 * @details 负责网络连接、数据收发和事件处理，epoll线程池
 * 防止相互包含 导致重复定义
 */
class Block_Epoll_Net;

//数据缓存
/**
 * @brief 数据缓冲区结构体
 * @details 用于存储待处理的网络数据，供线程池处理
 */
struct DataBuffer
{
    /**
     * @brief 构造函数
     * @param _pNet 网络对象指针
     * @param _sock 套接字描述符
     * @param _buf 数据缓冲区
     * @param _nlen 数据长度
     */
    DataBuffer( Block_Epoll_Net* _pNet,  int _sock , char* _buf , int _nlen )
        :pNet(_pNet),sockfd(_sock),buf(_buf),nlen(_nlen){}

    Block_Epoll_Net* pNet;  ///< 网络对象指针
    int sockfd;             ///< 套结字
    char* buf;              ///< 缓冲区
    int nlen;               ///< 数据长度

};

/**
 * @brief 线程安全的映射表模板类
 * @tparam K 键类型
 * @tparam V 值类型
 * @details 封装了map，提供线程安全的增删查操作 这是啥阿 我怎么不记得有这个
 */
template<class K , class V>
struct MyMap
{
public:
    /**
     * @brief 初始化互斥锁
     */
    MyMap(){
        pthread_mutex_init(&m_lock , NULL);
    }
    ~MyMap(){
        pthread_mutex_destroy(&m_lock);
    }

    //获取的结果 找不到 如果是对象 v  如果是指针 应该是NULL 规定该函数使用时, 调用是确保一定有
    /**
     * @brief 查找键对应的值
     * @param k 要查找的键
     * @param v 输出参数，存储找到的值
     * @return 找到返回true，否则返回false
     */
    bool find( K k , V& v)
    {
        pthread_mutex_lock(&m_lock );
		if( m_map.count(k) == 0 ){
			pthread_mutex_unlock(&m_lock );
			return false;
		}
		v = m_map[k];
		pthread_mutex_unlock(&m_lock );
		return true;
    }
    /**
     * @brief 插入键值对
     * @param k 键
     * @param v 值
     */
    void insert( K k , V v)
    {
        pthread_mutex_lock(&m_lock );
        m_map[k] = v;
        pthread_mutex_unlock(&m_lock );
    }
    /**
     * @brief 删除指定键的条目
     * @param k 要删除的键
     */
    void erase(K k )
    {
        pthread_mutex_lock(&m_lock );
        m_map.erase(k);
        pthread_mutex_unlock(&m_lock );
    }
    /**
     * @brief 判断键是否存在
     * @param k 要判断的键
     * @return 存在返回true，否则返回false
     */
    bool IsExist( K k )
    {
        bool flag = false;
        pthread_mutex_lock(&m_lock );
        if( m_map.count(k) > 0 )
            flag = true;
        pthread_mutex_unlock(&m_lock );
        return flag;
    }
private:
    pthread_mutex_t m_lock;     ///< 互斥锁 保证线程安全
    map<K , V> m_map;           ///< map容器
};


//事件结构
/**
 * @brief epoll事件结构体
 * @details 封装了epoll事件的相关信息，包括文件描述符、事件类型等
 */
struct myevent_s {

    int fd;                     ///< 关联的文件描述符（监听/客户端套接字）cfd listenfd
    int epoll_fd;               ///< epoll实例句柄 epoll_create 句柄
    int events;                 ///< 事件类型（EPOLLIN/EPOLLOUT等）EPOLLIN EPLLOUT
    int status;                 ///< 状态：1表示在监听树上，0表示不在 ？ status:1表示在监听事件中，0表示不在
    Block_Epoll_Net* pNet;

    /**
     * @brief 构造函数
     * @param _pNet 网络对象指针
     */
    myevent_s(Block_Epoll_Net* _pNet)
    {
        this->pNet = _pNet;
    }

    /**
     * @brief 设置事件关联的文件描述符和epoll句柄
     * @param fd 文件描述符
     * @param efd epoll实例句柄
     */
    void eventset(int fd ,int efd/*epoll_create返回的句柄*/)
    {
        this->fd = fd;
        this->events = 0;
        this->status = 0;
        epoll_fd = efd;
    }
    //上监听树
    /**
     * @brief 将事件添加到epoll监听树
     * @param events 事件类型
     */
    void eventadd( int events)
    {
        struct epoll_event epv = {0, {0}};
        int op;
        epv.data.ptr = this;
        epv.events = this->events = events;
        if (this->status == 1) {
            op = EPOLL_CTL_MOD;      ///< 已在树上，修改事件
        }
        else {
            op = EPOLL_CTL_ADD;      ///< 不在树上，添加事件
            this->status = 1;
        }
        int ret = epoll_ctl(epoll_fd, op, this->fd, &epv);
        if (ret < 0)
            printf("event add failed [fd=%d], events[%d]\n", this->fd, events);

        return;
    }
    //下监听树
    /**
     * @brief 将事件从epoll监听树移除
     */
    void eventdel()
    {
        struct epoll_event epv = {0, {0}};
        if (this->status != 1)
            return;
        epv.data.ptr = this;
        this->status = 0;
        epoll_ctl(epoll_fd, EPOLL_CTL_DEL, this->fd, &epv);
        return;
    }
};

/**
 * @brief 基于epoll的阻塞网络处理类
 * @details 实现TCP服务器的核心功能，包括监听、接受连接、数据收发和事件循环
 */
class Block_Epoll_Net
{
public:
    Block_Epoll_Net()
        : m_recv_callback(NULL),
          m_close_callback(NULL),
          m_listenEv(NULL),
          m_listenfd(-1),
          m_epoll_fd(-1),
          m_threadpool(NULL) {}
    ~Block_Epoll_Net();
public:

    //初始化 采用回调的方式, 解决数据接收与断线清理
    /**
         * @brief 初始化网络服务
         * @param port 监听端口
         * @param recv_callback 数据接收后的处理回调函数
         * @param close_callback 客户端断开连接后的清理回调函数（可选）
         * @return 初始化成功返回true，否则返回false
         */
    bool InitNet(int port, void (*recv_callback)(int, char*, int), void (*close_callback)(int) = NULL);
    //epoll事件循环
    /**
         * @brief epoll事件循环
         * @details 持续监听并处理epoll事件（连接请求、数据接收等）
         */
    void EventLoop();
    //发送数据
    /**
         * @brief 发送数据给客户端
         * @param fd 客户端套接字描述符
         * @param szbuf 数据缓冲区
         * @param nlen 数据长度
         * @return 发送成功的字节数
         */
    int SendData(int fd, char* szbuf , int nlen );

    //socket 设置
    /**
     * @brief 设置套接字为非阻塞模式
     * @param fd 套接字描述符
     */
    static void setNonBlockFd( int fd );

    /**
     * @brief 设置接收缓冲区大小
     * @param fd 套接字描述符
     */
    static void setRecvBufSize(int fd);

    /**
     * @brief 设置发送缓冲区大小
     * @param fd 套接字描述符
     */
    static void setSendBufSize(int fd);

    /**
     * @brief 禁用Nagle算法（无延迟发送）
     * @param fd 套接字描述符
     * @note nagle是一种tcp协议优化机制，旨在减少小数据包的频繁传输。
     * 当程序发送小块数据时，nagle会将这些数据缓存起来，直到收到前一个包的确认ack或积累到一定大小(mss)
     * 后再发送。核心目标是降低网络拥塞，但是会增加延迟
     * 五子棋背景是实施游戏，要通过TCP_NODELAY = 1禁用
     * 此时，TCP栈会立即发送数据，无需等待ACK或缓冲区填满
     */
    static void setNoDelay(int fd);

private:
    //接收处理回调函数
    /**
     * @brief 接收处理回调函数
     */
    void (*m_recv_callback)( int , char* , int );
    /**
     * @brief 客户端断开连接回调函数
     */
    void (*m_close_callback)( int );
    //循环读取指定字节数
    static bool recvAll(int fd, char* buf, int totalLen);
    //初始线程池
    /**
     * @brief 初始化线程池
     * @return 初始化成功返回true，否则返回false
     */
    bool InitThreadPool();
    /*接收数据和处理在两个线程完成 避免相互影响*/
    //线程函数 处理数据包
    /**
     * @brief 线程函数：处理接收到的数据缓冲区
     * @param arg 数据缓冲区指针
     * @return 无返回值
     */
    static void *Buffer_Deal(void *arg);
    //线程函数 接收数据
    /**
     * @brief 线程函数：接收数据
     * @param arg 事件结构体指针
     * @return 无返回值
     */
    static void *recv_task(void *arg);

    //epoll事件处理
    /**
     * @brief 处理新连接请求
     * @details 接受客户端连接并初始化相关事件
     */
    void accept_event();

    /**
     * @brief 处理数据接收事件
     * @param ev 事件结构体指针
     */
    void recv_event(myevent_s *ev); //接收: 事件到来recv_event --> 接收数据 recv_task -> 处理 Buffer_Deal

    /**
     * @brief 处理数据发送事件
     * @param ev 事件结构体指针
     */
    void epollout_event(myevent_s *ev);

    myevent_s * m_listenEv; ///< 监听套接字对应的事件

    int m_listenfd;         ///< 监听套接字

    int m_epoll_fd;         ///< epoll_create 句柄

    /*map*/MyMap< int , myevent_s*> m_mapSockfdToEvent; ///< 每一个套接字 对应一个事件结构
    /* 事件循环使用 */
    struct epoll_event events[MAX_EVENTS+1];    ///< epoll事件数组（事件循环用）
    //线程池相关
    thread_pool *m_threadpool;                  ///< 线程池指针


};

#endif // BLOCK_EPOLL_NET_H
