#include <TCPKernel.h>
#include "packdef.h"
#include <stdio.h>
#include <sys/time.h>
#include "clogic.h"

using namespace std;


// 设置网络协议映射
void TcpKernel::setNetPackMap()
{
    bzero(m_NetPackMap, sizeof(m_NetPackMap));
    m_logic->setNetPackMap();
}

TcpKernel::TcpKernel()
    : m_sql(NULL),
      m_tcp(NULL),
      m_logic(NULL)
{
    bzero(m_NetPackMap, sizeof(m_NetPackMap));
}

TcpKernel::~TcpKernel()
{
    if (m_logic)
    {
        delete m_logic;
        m_logic = NULL;
    }
    if (m_tcp)
    {
        delete m_tcp;
        m_tcp = NULL;
    }
    if (m_sql)
    {
        delete m_sql;
        m_sql = NULL;
    }
}

TcpKernel *TcpKernel::GetInstance()
{
    static TcpKernel kernel;
    return &kernel;
}

int TcpKernel::Open(int port)
{
    initRand();

    // 优先从环境变量读取数据库配置，未配置时回退到 packdef.h 默认值
    const char *dbHost = getenv("DB_HOST");
    if (!dbHost || dbHost[0] == '\0') dbHost = _DEF_DB_IP;
    const char *dbUser = getenv("DB_USER");
    if (!dbUser || dbUser[0] == '\0') dbUser = _DEF_DB_USER;
    const char *dbPwd = getenv("DB_PWD");
    if (!dbPwd) dbPwd = _DEF_DB_PWD;
    const char *dbName = getenv("DB_NAME");
    if (!dbName || dbName[0] == '\0') dbName = _DEF_DB_NAME;

    m_sql = new CMysql;
    if (!m_sql->ConnectMysql(dbHost, dbUser, dbPwd, dbName))
    {
        printf("Connect Mysql Failed... (host=%s, user=%s, db=%s)\n", dbHost, dbUser, dbName);
        delete m_sql;
        m_sql = NULL;
        return FALSE;
    }
    else
    {
        printf("MySql Connect Success... (host=%s, db=%s)\n", dbHost, dbName);
    }

    // 初始网络，同时注册收包回调与断线清理回调
    m_tcp = new Block_Epoll_Net;
    bool res = m_tcp->InitNet(port, &TcpKernel::DealData, &TcpKernel::DealClose);
    if (!res)
    {
        printf("Net init fail on port %d\n", port);
        delete m_tcp;
        m_tcp = NULL;
        return FALSE;
    }

    m_logic = new CLogic(this);
    setNetPackMap();

    return TRUE;
}

void TcpKernel::Close()
{
    if (m_sql)
    {
        m_sql->DisConnect();
    }
}

// 随机数初始化
void TcpKernel::initRand()
{
    struct timeval time;
    gettimeofday(&time, NULL);
    srand(time.tv_sec + time.tv_usec);
}

void TcpKernel::DealData(sock_fd clientfd, char *szbuf, int nlen)
{
    if (szbuf == NULL || nlen < (int)sizeof(PackType))
    {
        return;
    }

    TcpKernel *pKernel = TcpKernel::GetInstance();
    if (!pKernel || !pKernel->m_logic)
    {
        return;
    }

    PackType type = *(PackType*)szbuf;
    if ((type >= _DEF_PACK_BASE) && (type < _DEF_PACK_BASE + _DEF_PACK_COUNT))
    {
        PFUN pf = NetPackMap(type);
        if (pf)
        {
            (pKernel->m_logic->*pf)(clientfd, szbuf, nlen);
        }
    }
}

void TcpKernel::DealClose(sock_fd clientfd)
{
    TcpKernel *pKernel = TcpKernel::GetInstance();
    if (pKernel && pKernel->m_logic)
    {
        pKernel->m_logic->OnClientDisconnect(clientfd);
    }
}

void TcpKernel::EventLoop()
{
    if (!m_tcp)
    {
        fprintf(stderr, "EventLoop failed: m_tcp is NULL\n");
        return;
    }
    printf("event loop\n");
    m_tcp->EventLoop();
}

void TcpKernel::SendData(sock_fd clientfd, char *szbuf, int nlen)
{
    if (!m_tcp)
    {
        return;
    }
    m_tcp->SendData(clientfd, szbuf, nlen);
}
