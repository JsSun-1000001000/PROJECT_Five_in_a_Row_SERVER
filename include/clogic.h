#ifndef CLOGIC_H
#define CLOGIC_H

#include"TCPKernel.h"

/**
 * @brief 游戏逻辑处理核心类
 * @details 负责处理所有业务逻辑，包括用户注册、登录、房间管理、游戏命令转发等
 */
class CLogic
{
public:
    /**
     * @brief 构造函数
     * @param[in] pkernel指针 用来获取网络和数据库接口
     * @details 房间列表初始化为121个
     */
    CLogic( TcpKernel* pkernel ):m_roomUserList( 121 )
    {
        m_pKernel = pkernel;
        m_sql = pkernel->m_sql;
        m_tcp = pkernel->m_tcp;

        //initial mutex
        pthread_mutex_init( &m_roomListMutex, NULL );   ///< 初始化房间列表互斥锁
    }
    ~CLogic()
    {
        pthread_mutex_destroy( &m_roomListMutex );
    }
public:
    //设置协议映射
    /**
     * @brief 设置协议映射表
     * @details 将协议类型与对应的处理函数绑定，实现网络数据的分发处理\n
     * 怎么绑定的？\n
     * NetPackMap(a) = &CLogic::RegisterRq\n
     * #define NetPackMap(a)  TcpKernel::GetInstance()->m_NetPackMap[ a - _DEF_PACK_BASE ]\n
     */
    void setNetPackMap();
    /************** 发送数据*********************/
    /**
     * @brief 向客户端发送数据
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 数据缓冲区
     * @param[in] nlen 数据长度
     * @details SendData->TCPKernel::SendData->Block_Epoll_Net::SendData->return res
     */
    void SendData( sock_fd clientfd, char*szbuf, int nlen )
    {
        m_pKernel->SendData( clientfd ,szbuf , nlen );
    }
    /************** 网络处理 *********************/
    //注册
    /**
     * @brief 处理注册请求
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含注册信息的缓冲区
     * @param[in] nlen 数据长度
     */
    void RegisterRq(sock_fd clientfd, char*szbuf, int nlen);
    //登录
    /**
     * @brief 处理登录请求
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含登录信息的缓冲区
     * @param[in] nlen 数据长度
     */
    void LoginRq(sock_fd clientfd, char*szbuf, int nlen);

    /*
     * time 2025.12.26
     * add JoinZoneRq
     */
    //加入分区
    /**
     * @brief 处理加入分区请求
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含分区信息的缓冲区
     * @param[in] nlen 数据长度
     * @date 2025.12.26
     */
    void JoinZoneRq( sock_fd clientfd, char*szbuf, int nlen );
    /*
     * time 2025.12.27
     * LeaveZoneRq joinroomrq
    */
    /**
     * @brief 处理离开分区请求
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含分区信息的缓冲区
     * @param[in] nlen 数据长度
     * @date 2025.12.27
     */
    void LeaveZoneRq( sock_fd clientfd, char*szbuf, int nlen );
    /**
     * @brief 处理加入房间请求
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含分区信息的缓冲区
     * @param[in] nlen 数据长度
     * @date 2025.12.27
     */
    void JoinRoomRq( sock_fd clientfd, char*szbuf, int nlen );
    /*
     * time 2025.12.29
     * 离开房间
     */
    /**
     * @brief 处理离开房间请求
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含分区信息的缓冲区
     * @param[in] nlen 数据长度
     * @date 2025.12.29
     */
    void LeaveRoomRq( sock_fd clientfd, char*szbuf, int nlen );
    /*
     * time 2026.1.1
     */
    /**
     * @brief 处理分区信息查询请求
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含分区ID的缓冲区
     * @param[in] nlen 数据长度
     * @date 2026.1.1
     */
    void ZoneInfoRq( sock_fd clientfd, char*szbuf, int nlen );
    /*
     * time 2025.12.30
     * 五子棋游戏命令转发
    */
    /**
     * @brief 转发五子棋游戏命令
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含游戏命令的缓冲区
     * @param[in] nlen 数据长度
     * @date 2025.12.30
     */
    void FIL_MsgSendRq( sock_fd clientfd, char*szbuf, int nlen );
    //五子棋落子转发
    /**
     * @brief 转发五子棋落子信息
     * @param[in] clientfd 客户端套接字描述符
     * @param[in] szbuf 包含落子坐标的缓冲区
     * @param[in] nlen 数据长度
     */
    void FIL_PieceDownRq( sock_fd clientfd, char*szbuf, int nlen );
    /**
     * @brief 处理客户端异常断开连接，清理在线状态与房间占位
     * @param[in] clientfd 断开的客户端套接字描述符
     */
    void OnClientDisconnect( sock_fd clientfd );
    /*******************************************/

private:
    bool IsValidRoomId(int roomid) const
    {
        return roomid >= 1 && roomid < (int)m_roomUserList.size();
    }
    void RemoveUserFromRoom(int userid, int roomid, bool notifyOthers);

private:
    TcpKernel* m_pKernel;       ///< tcp内核指针
    CMysql * m_sql;             ///< 数据库操作指针
    Block_Epoll_Net * m_tcp;    ///< 网络层指针

    MyMap<int, std::shared_ptr<UserInfo>> m_mapIdToUserInfo;  ///< 用户id到用户信息的映射表（智能指针避免悬垂指针）
    MyMap<int, int> m_mapSockfdToId;                          ///< 套接字到用户id的映射表（用于断线清理）
    vector<list<int> >m_roomUserList;                         ///< 房间用户列表
    pthread_mutex_t m_roomListMutex;                          ///< 房间列表互斥锁
};

#endif // CLOGIC_H
