#include "clogic.h"

void CLogic::setNetPackMap()
{
    NetPackMap(_DEF_PACK_REGISTER_RQ)    = &CLogic::RegisterRq;
    NetPackMap(_DEF_PACK_LOGIN_RQ)       = &CLogic::LoginRq;
    NetPackMap(DEF_PACK_JOIN_ZONE)       = &CLogic::JoinZoneRq;
    NetPackMap(DEF_PACK_LEAVE_ZONE)      = &CLogic::LeaveZoneRq;
    NetPackMap(DEF_JOIN_ROOM_RQ)         = &CLogic::JoinRoomRq;
    NetPackMap(DEF_LEAVE_ROOM_RQ)        = &CLogic::LeaveRoomRq;

    NetPackMap(DEF_ZONE_INFO_RQ)         = &CLogic::ZoneInfoRq;

    NetPackMap(DEF_FIL_ROOM_READY)       = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_GAME_START)       = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_AI_BEGIN)         = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_AI_END)           = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_DISCARD_THIS)     = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_SURREND)          = &CLogic::FIL_MsgSendRq;
    NetPackMap(DEF_FIL_WIN)              = &CLogic::FIL_MsgSendRq;

    NetPackMap(DEF_FIL_PIECEDOWN)        = &CLogic::FIL_PieceDownRq;
}

#define _DEF_COUT_FUNC_    cout << "clientfd:" << clientfd << " " << __func__ << endl;

// 注册
void CLogic::RegisterRq(sock_fd clientfd, char* szbuf, int nlen)
{
    _DEF_COUT_FUNC_
    if (nlen < (int)sizeof(STRU_REGISTER_RQ))
    {
        return;
    }

    // 解析数据包 获取 tel password name，并做长度截断 + SQL 安全转义防注入
    STRU_REGISTER_RQ *rq = (STRU_REGISTER_RQ *)szbuf;
    STRU_REGISTER_RS rs;
    rs.result = register_fail;

    string safeTel = m_sql->EscapeString(rq->tel, _MAX_SIZE);
    string safeName = m_sql->EscapeString(rq->name, _MAX_SIZE);
    string safePwd = m_sql->EscapeString(rq->password, _MAX_SIZE);

    if (safeTel.empty() || safeName.empty() || safePwd.empty())
    {
        SendData(clientfd, (char *)&rs, sizeof(rs));
        return;
    }

    list<string> lstRes;
    char sqlstr[1000] = "";
    snprintf(sqlstr, sizeof(sqlstr), "select tel from t_user where tel = '%s';", safeTel.c_str());
    if (!m_sql->SelectMysql(sqlstr, 1, lstRes))
    {
        printf("RegisterRq select tel failed: %s\n", sqlstr);
        SendData(clientfd, (char *)&rs, sizeof(rs));
        return;
    }

    if (lstRes.size() > 0)
    {
        rs.result = tel_is_exist;
    }
    else
    {
        lstRes.clear();
        snprintf(sqlstr, sizeof(sqlstr), "select name from t_user where name = '%s';", safeName.c_str());
        if (!m_sql->SelectMysql(sqlstr, 1, lstRes))
        {
            printf("RegisterRq select name failed: %s\n", sqlstr);
            SendData(clientfd, (char *)&rs, sizeof(rs));
            return;
        }

        if (lstRes.size() > 0)
        {
            rs.result = name_is_exist;
        }
        else
        {
            snprintf(sqlstr, sizeof(sqlstr),
                     "insert into t_user ( tel, password, name ) values('%s','%s','%s');",
                     safeTel.c_str(), safePwd.c_str(), safeName.c_str());
            bool res = m_sql->UpdataMysql(sqlstr);
            if (!res)
            {
                printf("update failed: %s\n", sqlstr);
                rs.result = register_fail;
            }
            else
            {
                rs.result = register_success;
            }
        }
    }

    // 返回结果
    SendData(clientfd, (char *)&rs, sizeof(rs));
}

// 登录
void CLogic::LoginRq(sock_fd clientfd, char* szbuf, int nlen)
{
    _DEF_COUT_FUNC_
    if (nlen < (int)sizeof(STRU_LOGIN_RQ))
    {
        return;
    }

    STRU_LOGIN_RQ *rq = (STRU_LOGIN_RQ *)szbuf;
    STRU_LOGIN_RS rs;
    rs.result = user_not_exist;

    string safeTel = m_sql->EscapeString(rq->tel, _MAX_SIZE);
    string reqPwd(rq->password, strnlen(rq->password, _MAX_SIZE));

    char sqlstr[1000] = "";
    list<string> lstRes;
    snprintf(sqlstr, sizeof(sqlstr), "select id, password, name from t_user where tel = '%s';",
             safeTel.c_str());
    if (!m_sql->SelectMysql(sqlstr, 3, lstRes) || lstRes.size() < 3)
    {
        rs.result = user_not_exist;
        SendData(clientfd, (char *)&rs, sizeof(rs));
        return;
    }

    int id = atoi(lstRes.front().c_str());
    lstRes.pop_front();
    string strPasswd = lstRes.front();
    lstRes.pop_front();
    string strName = lstRes.front();
    lstRes.pop_front();

    if (reqPwd != strPasswd)
    {
        rs.result = password_error;
        SendData(clientfd, (char *)&rs, sizeof(rs));
        return;
    }

    rs.result = login_success;

    // 如果之前有在线会话：清理其旧房间占位与旧 sockfd 映射，shared_ptr 自动安全回收，避免悬垂指针
    std::shared_ptr<UserInfo> oldInfo;
    if (m_mapIdToUserInfo.find(id, oldInfo) && oldInfo)
    {
        if (oldInfo->m_roomid > 0)
        {
            RemoveUserFromRoom(id, oldInfo->m_roomid, true);
        }
        if (oldInfo->m_sockfd > 0 && oldInfo->m_sockfd != clientfd)
        {
            m_mapSockfdToId.erase(oldInfo->m_sockfd);
        }
        m_mapIdToUserInfo.erase(id);
    }

    // 保存新用户信息并绑定 sockfd <-> userid
    std::shared_ptr<UserInfo> info(new UserInfo());
    info->m_id = id;
    info->m_sockfd = clientfd;
    snprintf(info->m_userName, _MAX_SIZE, "%s", strName.c_str());

    snprintf(rs.name, _MAX_SIZE, "%s", strName.c_str());
    rs.userid = id;

    m_mapIdToUserInfo.insert(id, info);
    m_mapSockfdToId.insert(clientfd, id);

    // 返回结果 id name result
    SendData(clientfd, (char *)&rs, sizeof(rs));
}

void CLogic::JoinZoneRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d JoinZoneRq\n", clientfd);
    if (nlen < (int)sizeof(STRU_JOIN_ZONE))
    {
        return;
    }
    STRU_JOIN_ZONE *rq = (STRU_JOIN_ZONE *)szbuf;
    std::shared_ptr<UserInfo> info;
    if (!m_mapIdToUserInfo.find(rq->userid, info) || !info)
    {
        return;
    }
    info->m_zoneid = rq->zoneid;
}

void CLogic::LeaveZoneRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d LeaveZoneRq\n", clientfd);
    if (nlen < (int)sizeof(STRU_LEAVE_ZONE))
    {
        return;
    }
    STRU_LEAVE_ZONE *rq = (STRU_LEAVE_ZONE *)szbuf;
    std::shared_ptr<UserInfo> info;
    if (!m_mapIdToUserInfo.find(rq->userid, info) || !info)
    {
        return;
    }
    info->m_zoneid = 0;
}

/*
 * 加入房间请求：校验 roomid、防重复加入、加锁维护房间列表并在成功时同步房间成员信息
 */
void CLogic::JoinRoomRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d JoinRoomRq\n", clientfd);
    if (nlen < (int)sizeof(STRU_JOIN_ROOM_RQ))
    {
        return;
    }

    STRU_JOIN_ROOM_RQ *rq = (STRU_JOIN_ROOM_RQ *)szbuf;
    STRU_JOIN_ROOM_RS rs;
    rs.result = 0;

    // 校验房间号范围（合法为 1..120）
    if (!IsValidRoomId(rq->roomid))
    {
        SendData(clientfd, (char*)&rs, sizeof(rs));
        return;
    }

    std::shared_ptr<UserInfo> joinInfo;
    if (!m_mapIdToUserInfo.find(rq->userid, joinInfo) || !joinInfo)
    {
        SendData(clientfd, (char*)&rs, sizeof(rs));
        return;
    }

    list<int> tmplist;
    pthread_mutex_lock(&m_roomListMutex);
    list<int> &userlst = m_roomUserList[rq->roomid];

    // 防止同一用户重复加入同一个房间
    bool alreadyInRoom = false;
    for (auto ite = userlst.begin(); ite != userlst.end(); ++ite)
    {
        if (*ite == rq->userid)
        {
            alreadyInRoom = true;
            break;
        }
    }

    if (!alreadyInRoom)
    {
        switch (userlst.size())
        {
        case 0:
            rs.result = 1;
            rs.roomid = rq->roomid;
            rs.status = _host;
            rs.userid = rq->userid;
            userlst.push_back(rq->userid);
            joinInfo->m_roomid = rq->roomid;
            break;
        case 1:
            rs.result = 1;
            rs.roomid = rq->roomid;
            rs.status = _player;
            rs.userid = rq->userid;
            userlst.push_back(rq->userid);
            joinInfo->m_roomid = rq->roomid;
            break;
        default:
            rs.result = 0;
            break;
        }
    }
    tmplist = userlst;
    pthread_mutex_unlock(&m_roomListMutex);

    SendData(clientfd, (char*)&rs, sizeof(rs));

    // 仅在加入成功时才同步房间成员信息，避免房间满员失败时干扰房内玩家
    if (rs.result == 1 && !tmplist.empty())
    {
        int joinid = rq->userid;
        STRU_ROOM_MEMBER joinrq;
        joinrq.userid = joinid;
        joinrq.status = rs.status;
        snprintf(joinrq.name, _MAX_SIZE, "%s", joinInfo->m_userName);

        bool isFirst = true;
        for (auto ite = tmplist.begin(); ite != tmplist.end(); ++ite)
        {
            int status = isFirst ? _host : _player;
            isFirst = false;

            int roomMemid = *ite;
            if (roomMemid != joinid)
            {
                std::shared_ptr<UserInfo> MemInfo;
                if (!m_mapIdToUserInfo.find(roomMemid, MemInfo) || !MemInfo)
                {
                    continue;
                }
                STRU_ROOM_MEMBER Memrq;
                Memrq.userid = roomMemid;
                Memrq.status = status;
                snprintf(Memrq.name, _MAX_SIZE, "%s", MemInfo->m_userName);

                // 互相发送成员信息
                SendData(joinInfo->m_sockfd, (char *)&Memrq, sizeof(Memrq));
                SendData(MemInfo->m_sockfd, (char *)&joinrq, sizeof(joinrq));
            }
            else
            {
                // 自己给自己发一条
                SendData(joinInfo->m_sockfd, (char *)&joinrq, sizeof(joinrq));
            }
        }
    }
}

/*
 * 离开房间：全程加锁操作房间列表并拷贝通知列表，避免多线程迭代器失效
 */
void CLogic::LeaveRoomRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d LeaveRoomRq\n", clientfd);
    if (nlen < (int)sizeof(STRU_LEAVE_ROOM_RQ))
    {
        return;
    }

    STRU_LEAVE_ROOM_RQ *rq = (STRU_LEAVE_ROOM_RQ *)szbuf;
    if (!IsValidRoomId(rq->roomid))
    {
        return;
    }

    int leaveid = rq->userid;
    list<int> tmplist;

    pthread_mutex_lock(&m_roomListMutex);
    list<int> &lst = m_roomUserList[rq->roomid];
    tmplist = lst;

    if (rq->status == _host)
    {
        lst.clear();
    }
    else if (rq->status == _player)
    {
        for (auto ite = lst.begin(); ite != lst.end(); ++ite)
        {
            if (leaveid == *ite)
            {
                lst.erase(ite);
                break;
            }
        }
    }
    pthread_mutex_unlock(&m_roomListMutex);

    // 复位相关用户的 m_roomid，并将离开事件转发给房内其他成员
    for (auto ite = tmplist.begin(); ite != tmplist.end(); ++ite)
    {
        int memid = *ite;
        std::shared_ptr<UserInfo> memInfo;
        if (!m_mapIdToUserInfo.find(memid, memInfo) || !memInfo)
        {
            continue;
        }
        if (rq->status == _host || memid == leaveid)
        {
            if (memInfo->m_roomid == rq->roomid)
            {
                memInfo->m_roomid = 0;
            }
        }
        if (leaveid != memid)
        {
            SendData(memInfo->m_sockfd, szbuf, nlen);
        }
    }
}

void CLogic::ZoneInfoRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d ZoneInfoRq\n", clientfd);
    if (nlen < (int)sizeof(STRU_ZONE_INFO_RQ))
    {
        return;
    }

    STRU_ZONE_INFO_RQ *rq = (STRU_ZONE_INFO_RQ *)szbuf;
    STRU_ZONE_ROOM_INFO rs;
    rs.zoneid = rq->zoneid;

    pthread_mutex_lock(&m_roomListMutex);
    for (size_t i = 1; i < m_roomUserList.size() && i < DEF_ZONE_ROOM_COUNT; i++)
    {
        rs.roomInfo[i] = (int)m_roomUserList[i].size();
    }
    pthread_mutex_unlock(&m_roomListMutex);

    SendData(clientfd, (char*)&rs, sizeof(rs));
}

// 服务器转发五子棋游戏命令给房间内成员
void CLogic::FIL_MsgSendRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d FIL_MsgSendRq\n", clientfd);
    if (nlen < (int)sizeof(STRU_FIL_RQ))
    {
        return;
    }

    STRU_FIL_RQ *rq = (STRU_FIL_RQ *)szbuf;
    if (!IsValidRoomId(rq->roomid))
    {
        return;
    }

    list<int> tmplist;
    pthread_mutex_lock(&m_roomListMutex);
    tmplist = m_roomUserList[rq->roomid];
    pthread_mutex_unlock(&m_roomListMutex);

    for (auto ite = tmplist.begin(); ite != tmplist.end(); ++ite)
    {
        int userid = *ite;
        std::shared_ptr<UserInfo> info;
        if (!m_mapIdToUserInfo.find(userid, info) || !info)
        {
            continue;
        }
        SendData(info->m_sockfd, szbuf, nlen);
    }
}

// 五子棋落子转发
void CLogic::FIL_PieceDownRq(sock_fd clientfd, char *szbuf, int nlen)
{
    printf("clientfd:%d FIL_PieceDownRq\n", clientfd);
    if (nlen < (int)sizeof(STRU_FIL_PIECEDOWN))
    {
        return;
    }

    STRU_FIL_PIECEDOWN *rq = (STRU_FIL_PIECEDOWN *)szbuf;
    if (!IsValidRoomId(rq->roomid))
    {
        return;
    }

    list<int> tmplist;
    pthread_mutex_lock(&m_roomListMutex);
    tmplist = m_roomUserList[rq->roomid];
    pthread_mutex_unlock(&m_roomListMutex);

    for (auto ite = tmplist.begin(); ite != tmplist.end(); ++ite)
    {
        int userid = *ite;
        std::shared_ptr<UserInfo> info;
        if (!m_mapIdToUserInfo.find(userid, info) || !info)
        {
            continue;
        }
        SendData(info->m_sockfd, szbuf, nlen);
    }
}

void CLogic::RemoveUserFromRoom(int userid, int roomid, bool notifyOthers)
{
    if (!IsValidRoomId(roomid))
    {
        return;
    }

    list<int> tmplist;
    bool found = false;
    int leaveStatus = _player;

    pthread_mutex_lock(&m_roomListMutex);
    list<int> &lst = m_roomUserList[roomid];
    if (!lst.empty())
    {
        tmplist = lst;
        if (lst.front() == userid)
        {
            found = true;
            leaveStatus = _host;
            lst.clear();
        }
        else
        {
            for (auto ite = lst.begin(); ite != lst.end(); ++ite)
            {
                if (*ite == userid)
                {
                    found = true;
                    leaveStatus = _player;
                    lst.erase(ite);
                    break;
                }
            }
        }
    }
    pthread_mutex_unlock(&m_roomListMutex);

    if (!found)
    {
        return;
    }

    STRU_LEAVE_ROOM_RQ leaveRq;
    leaveRq.userid = userid;
    leaveRq.status = leaveStatus;
    leaveRq.roomid = roomid;

    for (auto ite = tmplist.begin(); ite != tmplist.end(); ++ite)
    {
        int memid = *ite;
        std::shared_ptr<UserInfo> memInfo;
        if (!m_mapIdToUserInfo.find(memid, memInfo) || !memInfo)
        {
            continue;
        }
        if (leaveStatus == _host || memid == userid)
        {
            if (memInfo->m_roomid == roomid)
            {
                memInfo->m_roomid = 0;
            }
        }
        if (notifyOthers && memid != userid)
        {
            SendData(memInfo->m_sockfd, (char *)&leaveRq, sizeof(leaveRq));
        }
    }
}

void CLogic::OnClientDisconnect(sock_fd clientfd)
{
    int userid = 0;
    if (!m_mapSockfdToId.find(clientfd, userid))
    {
        return;
    }
    m_mapSockfdToId.erase(clientfd);

    std::shared_ptr<UserInfo> info;
    if (!m_mapIdToUserInfo.find(userid, info) || !info)
    {
        return;
    }

    // 如果用户已经在新的连接上重新登录，避免误删新会话
    if (info->m_sockfd != clientfd)
    {
        return;
    }

    if (info->m_roomid > 0)
    {
        RemoveUserFromRoom(userid, info->m_roomid, true);
    }

    m_mapIdToUserInfo.erase(userid);
    printf("OnClientDisconnect cleaned userid=%d, fd=%d\n", userid, clientfd);
}
