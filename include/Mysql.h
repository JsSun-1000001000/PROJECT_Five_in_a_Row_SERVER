#ifndef _MYSQL_H
#define _MYSQL_H
#include "packdef.h"
#include <mysql/mysql.h>
#include<list>
#include<string>

using namespace  std;

/**
 * @brief 数据库操作类
 * @details 封装了MySQL数据库的连接、查询、更新等操作，提供线程安全的数据库访问
 */
class CMysql{
public:

    /**
     * @brief 连接MySQL数据库
     * @param server 数据库服务器地址
     * @param user 数据库用户名
     * @param password 数据库密码
     * @param database 数据库名称
     * @return 连接成功返回0，失败返回非0
     */
    int ConnectMysql(const char *server, const char *user, const char *password, const char *database);

    /**
     * @brief 执行查询SQL语句
     * @param szSql SQL查询语句
     * @param nColumn 查询结果的列数
     * @param lst 输出参数，存储查询结果（按行拼接）
     * @return 查询成功返回0，失败返回非0
     */
    int SelectMysql(char* szSql,int nColumn,list<string>& lst);

    /**
     * @brief 执行更新SQL语句（INSERT/UPDATE/DELETE等）
     * @param szsql SQL更新语句
     * @return 执行成功返回0，失败返回非0
     */
    int UpdataMysql(char *szsql);

    /**
     * @brief 断开数据库连接
     */
    void DisConnect();
private:
    MYSQL *conn;                ///< mysql连接句柄

    pthread_mutex_t m_lock;     ///< 互斥锁，保证数据库操作线程的安全
};




#endif
