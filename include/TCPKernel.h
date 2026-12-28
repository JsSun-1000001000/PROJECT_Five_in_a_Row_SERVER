#ifndef _TCPKERNEL_H
#define _TCPKERNEL_H


#include"block_epoll_net.h"
#include "Mysql.h"


//类成员函数指针 , 用于定义协议映射表
class TcpKernel;
typedef int sock_fd;    ///< 套接字描述符类型定义

/**
 * @brief 协议映射宏
 * @param a 协议类型
 * @return 映射表中对应的处理函数指针
 */
#define NetPackMap(a)  TcpKernel::GetInstance()->m_NetPackMap[ a - _DEF_PACK_BASE ]

class CLogic;
/**
 * @brief 逻辑处理函数指针类型
 * @param clientfd 客户端套接字
 * @param szbuf 数据缓冲区
 * @param nlen 数据长度
 */
typedef void (CLogic::*PFUN)(sock_fd,char*,int nlen);

/**
 * @brief TCP内核类（懒汉式？）
 * @details 整合网络层和数据库层，负责核心服务的启动、事件循环和协议分发
 */
class TcpKernel
{
public:
    ///< 单例模式
    static TcpKernel* GetInstance();

    ///< 开启核心服务
    /**
     * @brief 开启核心服务
     * @param port 监听端口
     * @return 启动成功返回0，失败返回非0
     */
    int Open(int port);
    ///< 初始化随机数
    void initRand();

    //设置协议映射
    /**
     * @brief 设置协议映射表
     * @details 调用CLogic的setNetPackMap完成协议与处理函数的绑定
     */
    void setNetPackMap();

    ///< 关闭核心服务
    void Close();

    //处理网络接收
    /**
     * @brief 处理网络接收的数据
     * @param clientfd 客户端套接字
     * @param szbuf 数据缓冲区
     * @param nlen 数据长度
     */
    static void DealData(sock_fd clientfd, char*szbuf, int nlen);

    /**
     * @brief 处理客户端断开连接
     * @param clientfd 断开的客户端套接字
     */
    static void DealClose(sock_fd clientfd);

    //事件循环
    /**
     * @brief 事件循环
     * @details 调用网络层的EventLoop持续处理事件
     */
    void EventLoop();

    //发送数据
    /**
     * @brief 发送数据给客户端
     * @param clientfd 客户端套接字
     * @param szbuf 数据缓冲区
     * @param nlen 数据长度
     */
    void SendData( sock_fd clientfd, char*szbuf, int nlen );

private:
    TcpKernel();
    ~TcpKernel();
    //数据库
    CMysql * m_sql;     ///< 数据库操作指针
    //网络
    Block_Epoll_Net * m_tcp;    ///< epollnet指针
    //协议映射表
    PFUN m_NetPackMap[_DEF_PACK_COUNT];     ///< 协议映射表（协议类型到处理函数）

    CLogic* m_logic;        ///< 逻辑处理实例
    friend class CLogic;    ///< 友元类，允许CLogic访问私有成员
};

#endif
