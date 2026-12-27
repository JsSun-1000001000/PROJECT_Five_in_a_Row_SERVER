#include "clogic.h"

void CLogic::setNetPackMap()
{
    NetPackMap(_DEF_PACK_REGISTER_RQ)    = &CLogic::RegisterRq;
    NetPackMap(_DEF_PACK_LOGIN_RQ)       = &CLogic::LoginRq;
    NetPackMap(DEF_PACK_JOIN_ZONE)       = &CLogic::JoinZoneRq;
    NetPackMap(DEF_PACK_LEAVE_ZONE)      = &CLogic::LeaveZoneRq;
    NetPackMap(DEF_JOIN_ROOM_RQ)         = &CLogic::JoinRoomRq;
    NetPackMap(DEF_LEAVE_ROOM_RQ)        = &CLogic::LeaveRoomRq;

    NetPackMap(DEF_ZONE_INFO_RQ)        = &CLogic::ZoneInfoRq;

    NetPackMap(DEF_FIL_ROOM_READY)       = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_GAME_START)       = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_AI_BEGIN)         = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_AI_END)           = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_DISCARD_THIS)     = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_SURREND)          = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_WIN)              = &CLogic::FIL_MsgSendRq;

    NetPackMap(DEF_FIL_PIECEDOWN)        = &CLogic::FIL_PieceDownRq;




}

#define _DEF_COUT_FUNC_    cout << "clientfd:"<< clientfd << __func__ << endl;

//注册
void CLogic::RegisterRq(sock_fd clientfd,char* szbuf,int nlen)
{
    //cout << "clientfd:"<< clientfd << __func__ << endl;
    _DEF_COUT_FUNC_
    //解析数据包 获取tel pasword name
    STRU_REGISTER_RQ * rq = (STRU_REGISTER_RQ *)szbuf;
    STRU_REGISTER_RS  rs;
    //根据tel 查数据库 看有没有
    list<string> lstRes;
    char sqlstr[1000] = "";
    sprintf( sqlstr, "select tel form t_user where tel = '%s';", rq->tel);
    m_sql->SelectMysql( sqlstr, 1, lstRes );
    //有返回结果 没有看接下来的昵称 有返回结果 没有注册成功
    //更新数据库 写表
    if( lstRes.size() > 0){
        rs.result = tel_is_exist;
    }
    else{
        lstRes.clear();
        sprintf( sqlstr, "select name form t_user where name = '%s';", rq->name);
        m_sql->SelectMysql( sqlstr, 1, lstRes );
        if( lstRes.size() > 0 ){
            rs.result = name_is_exist;
        }
        else{
            rs.result = register_success;
            sprintf( sqlstr, "insert into t_user ( tel, password, name ) value('%s','%s','%s');",
                     rq->tel, rq->password, rq->name );
            bool res = m_sql->UpdataMysql( sqlstr );
            if(!res){
                printf("update failed: %s\n", sqlstr);
            }
        }
    }
    //返回结果
    SendData( clientfd, (char * )&rs, sizeof(rs) );
}

//登录
void CLogic::LoginRq(sock_fd clientfd ,char* szbuf,int nlen)
{
    //cout << "clientfd:"<< clientfd << __func__ << endl;
    _DEF_COUT_FUNC_

    //STRU_LOGIN_RS rs;
    //rs.result = password_error;
    //SendData( clientfd , (char*)&rs , sizeof rs );

    //拆包 获取tel password
    STRU_LOGIN_RQ * rq = (STRU_LOGIN_RQ *)szbuf;
    STRU_LOGIN_RS rs;
    //根据tel查询id password name
    char sqlstr[1000] = "";
    list<string> lstRes;
    sprintf( sqlstr, "select id, password, name from t_user where tel = '%s';"
             , rq->tel );
    m_sql->SelectMysql( sqlstr, 3, lstRes );
    //没有返回结果 有看密码是否一致 不一致返回结果
    if( lstRes.size()==0 ){
        rs.result = user_not_exist;
    }
    else{
        int id = atoi( lstRes.front().c_str() );
        lstRes.pop_front();
        string strPasswd = lstRes.front();
        lstRes.pop_front();
        string strName = lstRes.front();
        lstRes.pop_front();
        if( strcmp( rq->password, strPasswd.c_str()) !=0 ){
            rs.result = password_error;
        }
        else{
            rs.result = login_success;
            UserInfo *info = nullptr;
            //如果之前有用户信息 强制下线 回收
            if( m_mapIdToUserInfo.find( id,info ) ){
                //强直下线

                //回收
                m_mapIdToUserInfo.erase(id);
                delete info;
            }
            //一致，把套结字和id捆绑在一起————非常重要
            //保存用户信息
            info = new UserInfo;
            info->m_id = id;
            info->m_sockfd = clientfd;
            strcpy( info->m_userName, strName.c_str() );

            strcpy( rs.name, strName.c_str() );
            rs.userid = id;
            //id 捆绑套结字
            m_mapIdToUserInfo.insert( id, info );
            //返回结果id name result
            SendData( clientfd, (char *)&rs, sizeof(rs) );
            //好友列表

            //离线信息

            //推送信息

            return;
        }
    }
    SendData( clientfd, (char *)&rs, sizeof(rs) );
}
/*
 * time 2025.12.26
 * add JoinZoneRq
 */
void CLogic::JoinZoneRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d JoinZoneRq\n", clientfd);
    //拆包
    STRU_JOIN_ZONE *rq = (STRU_JOIN_ZONE *)szbuf;
    UserInfo* info = nullptr;
    if( !m_mapIdToUserInfo.find( rq->userid, info) ){
        return;
    }
    info->m_zoneid = rq->zoneid;
}

void CLogic::LeaveZoneRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d LeaveZoneRq\n", clientfd);
    STRU_LEAVE_ZONE *rq = ( STRU_LEAVE_ZONE * )szbuf;
    UserInfo* info = nullptr;
    if( !m_mapIdToUserInfo.find( rq->userid, info) ){
        return;
    }
    info->m_zoneid = 0;
}
/*
 * time 2025.12.27
 * joinroomrq
 * 加入房间请求 加入时可能有多个线程同时有客户端请求 房间列表应该加锁处理
*/
void CLogic::JoinRoomRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d JoinRoomRq\n", clientfd);
    //拆包
    STRU_JOIN_ROOM_RQ * rq = (STRU_JOIN_ROOM_RQ *)szbuf;
    STRU_JOIN_ROOM_RS rs;
    list<int> tmplist;
    pthread_mutex_lock( &m_roomListMutex );
    list<int> & userlst = m_roomUserList[rq->roomid];
    //首先 0-120数组 看房间里人数
    //0 加入房间的就是 房主 返回
    //1 玩家 需要同步信息 玩家给加入的人发 加入的人给玩家发
    //2 加入失败
    switch( userlst.size() ){
    case 0:
        rs.result = 1;
        rs.roomid = rq->roomid;
        rs.status = _host;
        rs.userid = rq->userid;
        userlst.push_back( rq->userid );
        break;
    case 1:
        rs.result = 1;
        rs.roomid = rq->roomid;
        rs.status = _player;
        rs.userid = rq->userid;
        userlst.push_back( rq->userid );
        break;
    case 2:
        rs.result = 0;
        break;
    default:
        rs.result = 0;
        break;
    }
    tmplist = userlst;
    pthread_mutex_unlock( &m_roomListMutex );

    SendData( clientfd, (char*)&rs, sizeof(rs) );
    //player to host and host to player
    //size 为1 自己给自己发
    if( tmplist.size() > 0 ){
        //这个loginid名字起的不好
        int joinid = rq->userid;
        //根据id拿到用户信息
        UserInfo* joinInfo = nullptr;
        if( !m_mapIdToUserInfo.find(joinid, joinInfo))return;
        //写成员信息的请求
        STRU_ROOM_MEMBER joinrq;
        joinrq.userid = joinid;
        joinrq.status = rs.status;
        strcpy( joinrq.name, joinInfo->m_userName );
        //time 2025.12.29 CLogic JoinRoomRq fix bug change false into true
        //fix bug bug change true into false
        bool flag = false;
        for( auto ite = tmplist.begin(); ite != tmplist.end(); ++ite){
            int status = _player;
            if(!flag){
                status = _host;
                flag = false;
            }
            int roomMemid = *ite;
            if(roomMemid != joinid){
                //根据id拿到用户信息
                UserInfo* MemInfo = nullptr;
                if( !m_mapIdToUserInfo.find(roomMemid, MemInfo))continue;
                //写成员信息的请求
                STRU_ROOM_MEMBER Memrq;
                Memrq.userid = roomMemid;
                Memrq.status = status;
                strcpy( Memrq.name, MemInfo->m_userName );
                //互相发送
                SendData( joinInfo->m_sockfd, (char *)&Memrq, sizeof(Memrq) );
                SendData( MemInfo->m_sockfd, (char *)&joinrq, sizeof(joinrq) );
            }
            else{
                //自己给自己发一条
                SendData( joinInfo->m_sockfd, (char *)&joinrq, sizeof(joinrq) );
            }
        }
    }
}
/*
 * time 2025.12.29
 * 离开房间
 */
void CLogic::LeaveRoomRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d LeaveRoomRq\n", clientfd);
    //拆包
    STRU_LEAVE_ROOM_RQ *rq = (STRU_LEAVE_ROOM_RQ *)szbuf;
    //谁 什么身份 离开哪个房间
    //rq->roomid;
    //rq->status;
    int leaveid = rq->userid;
    //根据身份不同 房主 player 操作 list 房间信息
    list<int>& lst = m_roomUserList[rq->roomid];
    //给除了这个离开的人之外的所有人发离开信息
    for(auto ite = lst.begin();ite!=lst.end();++ite){
        int memid = *ite;
        //time 2025.12.29 fix bug: send data to leaveid... why send data to myself?
        if( leaveid != memid ){
            UserInfo* memInfo = nullptr;
            if( !m_mapIdToUserInfo.find( memid, memInfo ) ) continue;
            SendData( memInfo->m_sockfd, szbuf, nlen );
            printf("clientfd:%d LeaveRoomRq SEND-FINISH\n", clientfd);
        }
        printf("clientfd:%d LeaveRoomRq FOR-CIRCLE finish\n", clientfd);
    }
    pthread_mutex_lock( &m_roomListMutex );
    if( rq->status == _host ){
        printf("clientfd:%d LeaveRoomRq HOST——LEAVE finish\n", clientfd);
        lst.clear();
    }
    else if( rq->status == _player ){
        //找到离开的人 清掉
        for(auto ite = lst.begin();ite!=lst.end();++ite){
            if( leaveid == *ite ){
                ite = lst.erase(ite);
                printf("clientfd:%d LeaveRoomRq FOR-CIRCLE PLAYER——LEAVE finish\n", clientfd);
                break;
            }
        }
    }
    pthread_mutex_unlock( &m_roomListMutex );

    printf("clientfd:%d LeaveRoomRq FINISH \n", clientfd);
    //当前人的离开要发给房间里的所有人
    /* 个人想法:
     * 当前人的离开要发给房间里的所有人
     * 个人感觉怪怪的 只发给房间里的人就够了么？
     * 如果有第三个人在，他也应该能看到房间状态的实时变化，
     * 如果第三个人是刚进入五子棋大厅，他可以获得房间的最新状况，
     * 如果是在五子棋大厅挂机，他应该是看不到其他房间的玩家流动的吧
     * 如果这样的话，
     * 个人的结构体里面应该加上是否在线的信息，将任何人的加入退出情况发给所有人
     * 如果可以的话，房间信息不应该用list存储，我的话应该会用拉链法的哈希表
     * 理由如下：1、房间的个数不需要频繁的变化，数组完全能够；
     * 2、房间内部是链表存储，加入退出很容易，头节点指向的就是房主，可以剩下一个int变量的空间？
     * ---------------------分割线------------------------
     * 确实解决了 单独写了一个协议，每隔几秒更新一次。。。
     * 但还有问题 房间满了怎么不上锁呢？？？？
     * 上锁了 没事了 我是傻逼
     */

}

void CLogic::ZoneInfoRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d ZoneInfoRq\n", clientfd);
    //拆包
    STRU_ZONE_INFO_RQ * rq = (STRU_ZONE_INFO_RQ *)szbuf;
    STRU_ZONE_ROOM_INFO rs;
    rs.zoneid = rq->zoneid;
    //根据专区拿到房间列表
    for( int i = 1; i < m_roomUserList.size(); i++ ){
        list<int>& lst = m_roomUserList[i];
        rs.roomInfo[i] = lst.size();
    }
    SendData( clientfd, (char*)&rs, sizeof(rs) );
}
//服务器转发五子棋游戏命令给房间内成员
void CLogic::FIL_MsgSendRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d FIL_MsgSendRq\n", clientfd);

    //拆包
    STRU_FIL_RQ * rq = (STRU_FIL_RQ *)szbuf;
    //什么专区 什么房间 谁 发了什么
    //根据专区 拿到房间列表 根据房间列表 拿到房间内成员 转发给房间里所有人
    rq->zoneid;//根据专区 拿到房间列表
    list<int>& lstRes = m_roomUserList [ rq->roomid ];
    for( auto ite = lstRes.begin(); ite!=lstRes.end(); ++ite){
        int userid = *ite;
        UserInfo* info = nullptr;
        if( !m_mapIdToUserInfo.find( userid, info ) )continue;
        SendData( info->m_sockfd, szbuf, nlen );
    }
}
//五子棋落子转发
void CLogic::FIL_PieceDownRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d FIL_PieceDownRq\n", clientfd);

    //拆包
    STRU_FIL_PIECEDOWN * rq = (STRU_FIL_PIECEDOWN *)szbuf;
    //什么专区 什么房间 谁 发了什么
    //根据专区 拿到房间列表 根据房间列表 拿到房间内成员 转发给房间里所有人
    rq->zoneid;//根据专区 拿到房间列表
    list<int>& lstRes = m_roomUserList [ rq->roomid ];
    for( auto ite = lstRes.begin(); ite!=lstRes.end(); ++ite){
        int userid = *ite;
        UserInfo* info = nullptr;
        if( !m_mapIdToUserInfo.find( userid, info ) )continue;
        SendData( info->m_sockfd, szbuf, nlen );
    }
}
















