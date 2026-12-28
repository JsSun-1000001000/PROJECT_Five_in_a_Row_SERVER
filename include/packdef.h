#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <sys/epoll.h>
#include <pthread.h>
#include <signal.h>
#include <errno.h>
#include "err_str.h"
#include <malloc.h>

#include <iostream>
#include <map>
#include <list>
#include <memory>


//边界值
#define _DEF_SIZE           45                  ///< 默认大小
#define _DEF_BUFFERSIZE     1000                ///< 默认缓冲区大小
#define _DEF_PORT           8000                ///< 默认端口号
#define _DEF_SERVERIP       "0.0.0.0"           ///< 默认服务器IP
#define _DEF_LISTEN         128                 ///< 监听队列大小
#define _DEF_EPOLLSIZE      4096                ///< epoll默认大小
#define _DEF_IPSIZE         16                  ///< IP地址字符串长度
#define _DEF_COUNT          10                  ///< 默认计数
#define _DEF_TIMEOUT        10                  ///< 默认超时时间（秒）
#define _DEF_SQLIEN         400                 ///< SQL语句缓冲区长度
#define TRUE                true                ///< 布尔真
#define FALSE               false               ///< 布尔假



/*-------------数据库信息（默认回退值，优先使用环境变量 DB_HOST/DB_USER/DB_PWD/DB_NAME）-----------------*/
#define _DEF_DB_NAME    "PlayHall"              ///< 数据库名称
#define _DEF_DB_IP      "localhost"             ///< 数据库IP
#define _DEF_DB_USER    "root"                  ///< 数据库用户名
#define _DEF_DB_PWD     "12345"                 ///< 数据库密码
/*--------------------------------------*/
#define _MAX_PATH           (260)               ///< 最大路径长度
#define _DEF_BUFFER         (4096)              ///< 默认缓冲区大小
#define _DEF_CONTENT_SIZE	(1024)              ///< 内容缓冲区大小
#define _MAX_SIZE           (40)                ///< 字符串最大长度
#define _DEF_MAX_PACK_SIZE  (65536)             ///< 单包最大允许字节数（防止异常包OOM）

//自定义协议   先写协议头 再写协议结构
//登录 注册 获取好友信息 添加好友 聊天 发文件 下线请求
#define _DEF_PACK_BASE	(10000)                           ///< 协议基础编号
#define _DEF_PACK_COUNT (100)                             ///< 协议数量上限

//注册
#define _DEF_PACK_REGISTER_RQ	(_DEF_PACK_BASE + 0 )     ///< 注册请求协议
#define _DEF_PACK_REGISTER_RS	(_DEF_PACK_BASE + 1 )     ///< 注册响应协议
//登录
#define _DEF_PACK_LOGIN_RQ	(_DEF_PACK_BASE + 2 )         ///< 登录请求协议
#define _DEF_PACK_LOGIN_RS	(_DEF_PACK_BASE + 3 )         ///< 登录响应协议


//返回的结果
//注册请求的结果
#define tel_is_exist		(0)                           ///< 手机号已存在
#define register_success	(1)                           ///< 注册成功
#define name_is_exist       (2)                           ///< 昵称已存在
#define register_fail       (3)                           ///< 注册失败（数据库写入异常）
//登录请求的结果
#define user_not_exist		(0)                           ///< 用户不存在
#define password_error		(1)                           ///< 密码错误
#define login_success		(2)                           ///< 登录成功


typedef int PackType;                                     ///< 协议类型定义

//协议结构
//注册
/**
 * @brief 注册请求协议结构
 */
typedef struct STRU_REGISTER_RQ
{
    /**
     * @brief 需要手机号码 , 密码, 昵称
     */
    STRU_REGISTER_RQ():type(_DEF_PACK_REGISTER_RQ)
    {
        memset( tel  , 0, sizeof(tel));
        memset( name  , 0, sizeof(name));
        memset( password , 0, sizeof(password) );
    }
    //需要手机号码 , 密码, 昵称
    PackType type;              ///< 协议类型（_DEF_PACK_REGISTER_RQ）
    char tel[_MAX_SIZE];        ///< 手机号
    char name[_MAX_SIZE];       ///< 昵称
    char password[_MAX_SIZE];   ///< 密码

}STRU_REGISTER_RQ;

/**
 * @brief 注册响应协议结构
 */
typedef struct STRU_REGISTER_RS
{
    //回复结果
    STRU_REGISTER_RS(): type(_DEF_PACK_REGISTER_RS) , result(register_success)
    {
    }
    PackType type;  ///< 协议类型（_DEF_PACK_REGISTER_RS）
    int result;     ///< 注册结果（tel_is_exist/register_success/name_is_exist）

}STRU_REGISTER_RS;

//登录
/**
 * @brief 登录请求协议结构
 */
typedef struct STRU_LOGIN_RQ
{
    //登录需要: 手机号 密码
    STRU_LOGIN_RQ():type(_DEF_PACK_LOGIN_RQ)
    {
        memset( tel , 0, sizeof(tel) );
        memset( password , 0, sizeof(password) );
    }
    PackType type;              ///< 协议类型（_DEF_PACK_LOGIN_RQ）
    char tel[_MAX_SIZE];        ///< 手机号
    char password[_MAX_SIZE];   ///< 密码

}STRU_LOGIN_RQ;

/**
 * @brief 登录响应协议结构
 */
typedef struct STRU_LOGIN_RS
{
    // 需要 结果 , 用户的id
    STRU_LOGIN_RS(): type(_DEF_PACK_LOGIN_RS) , result(login_success),userid(0)
    {
        memset( name , 0, sizeof(name) );
    }
    PackType type;           ///< 协议类型（_DEF_PACK_LOGIN_RS）
    int result;              ///< 登录结果（user_not_exist/password_error/login_success）
    int userid;              ///< 用户ID（登录成功时有效）
    char name[_MAX_SIZE];    ///< 用户名（登录成功时有效）

}STRU_LOGIN_RS;

/**
 * @brief 用户信息结构体
 * @details 存储用户的基本信息，包括套接字、ID、房间号等
 */
typedef struct UserInfo
{
    UserInfo()
    {
        m_sockfd = 0;
        m_id = 0;
        m_roomid = 0;
        m_zoneid = 0;
        memset(m_userName, 0, _MAX_SIZE);
        //m_videofd = 0;
        //m_audiofd = 0;
    }
    int m_sockfd;                   ///< 客户端套接字描述符
    int m_id;                       ///< 用户ID
    int m_roomid;                   ///< 所在房间ID
    int m_zoneid;                   ///< 所在分区ID
    char m_userName[_MAX_SIZE];     ///< 用户名

    //int m_videofd;
    //int m_audiofd;
}UserInfo;

/*------------------------------------游戏相关------------------------------------*/

#define DEF_PACK_JOIN_ZONE      (_DEF_PACK_BASE + 4 )
#define DEF_PACK_LEAVE_ZONE     (_DEF_PACK_BASE + 5 )

enum ENUM_PLAY_ZONE{Five_in_Line = 0x10, E_L_S, D_D_Z};
//加入专区
struct STRU_JOIN_ZONE{
    //解决这是什么包 谁加入哪个专区
    STRU_JOIN_ZONE():type(DEF_PACK_JOIN_ZONE),userid(0),zoneid(0){

    }
    PackType type;
    int userid;
    int zoneid;
};
//退出专区
struct STRU_LEAVE_ZONE{
    //解决这是什么包 谁退出哪个区
    STRU_LEAVE_ZONE():type(DEF_PACK_LEAVE_ZONE),userid(0){

    }
    PackType type;
    int userid;
};

//专区内每个房间人数————和视频里的不一样 注意
#define DEF_ZONE_ROOM_INFO ( _DEF_PACK_BASE + 10 )
#define DEF_ZONE_INFO_RQ   ( _DEF_PACK_BASE + 11 )
#define DEF_ZONE_ROOM_COUNT 121
struct STRU_ZONE_INFO_RQ{

    STRU_ZONE_INFO_RQ():type( DEF_ZONE_INFO_RQ )
        ,zoneid(0)
    {

    }
    PackType type;
    int zoneid;
};
struct STRU_ZONE_ROOM_INFO{
    STRU_ZONE_ROOM_INFO():type( DEF_ZONE_ROOM_INFO )
        ,zoneid(0)
    {
        memset( roomInfo, 0, sizeof( roomInfo ));
    }
    PackType type;
    int zoneid;
    int roomInfo[ DEF_ZONE_ROOM_COUNT ];
};
/*p.s.上面这个只有这些还不够，还要有询问专区的包...*/

#define DEF_JOIN_ROOM_RQ    (_DEF_PACK_BASE + 6 )

//加入房间
struct STRU_JOIN_ROOM_RQ{
    //解决这是什么包 谁加入哪个房间
    STRU_JOIN_ROOM_RQ():type(DEF_JOIN_ROOM_RQ),userid(0),roomid(0){

    }
    PackType type;
    int userid;
    int roomid;
};//发给服务器 服务器会同步房间成员信息

//房间 为了避免0 出现歧义 房间号是0 还是没有初始化 把0让出来 1-120

#define DEF_JOIN_ROOM_RS    (_DEF_PACK_BASE + 7 )
enum ENUM_ROOM_STATUS{ _host, _player, _watcher };//房主 玩家 观战者
//加入房间回复
struct STRU_JOIN_ROOM_RS{
    //解决这是什么包 谁 哪个房间 叫什么名字
    STRU_JOIN_ROOM_RS():type( DEF_JOIN_ROOM_RS ),
        userid(0),
        roomid(0),
        status(_host),
        result(1){

    }
    PackType type;
    int userid;
    int roomid;
    int status;
    int result;// 0 fail 1 success
};

#define DEF_ROOM_MEMBER     ( _DEF_PACK_BASE + 8 )
//房间成员
struct STRU_ROOM_MEMBER{
    //解决这是什么包 谁 哪个房间 叫什么名字
    STRU_ROOM_MEMBER():type( DEF_ROOM_MEMBER ),
        userid(0), status(_player){
        memset( name, 0, sizeof(name) );
    }
    PackType type;
    int userid;
    //加上身份
    int status;
    char name[_MAX_SIZE];
};

#define DEF_LEAVE_ROOM_RQ   ( _DEF_PACK_BASE + 9 )
//退出房间
struct STRU_LEAVE_ROOM_RQ{
    //解决这是什么包 谁 退出了房间
    STRU_LEAVE_ROOM_RQ():type( DEF_LEAVE_ROOM_RQ ),
        userid(0),status(_player),roomid(0){

    }
    PackType type;
    int userid;
    int status;
    int roomid;
};//会被转发 如果自己不是房主 房主退出 自己也跟着退出

/*
 * time 2025.12.30
 * author jssun
 * description: 五子棋相关协议
 */
/*------------------------------------游戏相关------------------------------------*/
//五子棋相关
#define DEF_FIL_ROOM_READY      ( _DEF_PACK_BASE + 12 )
#define DEF_FIL_GAME_START      ( _DEF_PACK_BASE + 13 )
#define DEF_FIL_AI_BEGIN        ( _DEF_PACK_BASE + 14 )
#define DEF_FIL_AI_END          ( _DEF_PACK_BASE + 15 )
#define DEF_FIL_DISCARD_THIS    ( _DEF_PACK_BASE + 16 )
#define DEF_FIL_SURREND         ( _DEF_PACK_BASE + 17 )
#define DEF_FIL_PIECEDOWN       ( _DEF_PACK_BASE + 18 )
#define DEF_FIL_WIN             ( _DEF_PACK_BASE + 19 )

//游戏的准备
//准备 开始 胜利 托管 弃权 投降 落子
struct STRU_FIL_RQ{
    STRU_FIL_RQ( PackType _type ):type( _type ),
        userid(0),
        zoneid(0),
        roomid(0){

    }
    PackType type;
    int userid;
    int zoneid;
    int roomid;
};//只有知道 什么专区 什么房间 才能找到相应的人

//采用另一种方式 利用客户端直到准备的个数以及开放开始
//这个不用了 先留在这里
struct STRU_FIL_RS{//当所有人都准备好 需要开始 都准备才能开始，2种方式 根据客户端判断 服务器发包给你
    PackType type;
    int userid;
    int zoneid;
    int roomid;
};
//落子
struct STRU_FIL_PIECEDOWN{//什么专区的什么房间 谁在xy位置放了一个什么子
    STRU_FIL_PIECEDOWN():type( DEF_FIL_PIECEDOWN ),
        userid(0),
        zoneid(0),
        roomid(0),
        color(0),
        x(-1),
        y(-1){

    }
    PackType type;
    int userid;
    int zoneid;
    int roomid;
    int color;
    int x;
    int y;
};


