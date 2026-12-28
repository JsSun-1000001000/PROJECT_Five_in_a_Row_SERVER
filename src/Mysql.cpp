#include "Mysql.h"
#include <vector>


CMysql::CMysql()
    : conn(NULL)
{
    pthread_mutex_init(&m_lock, NULL);
}

CMysql::~CMysql()
{
    DisConnect();
    pthread_mutex_destroy(&m_lock);
}

int CMysql::ConnectInternal()
{
    if (conn != NULL)
    {
        mysql_close(conn);
        conn = NULL;
    }

    conn = mysql_init(NULL);
    if (conn == NULL)
    {
        fprintf(stderr, "mysql_init failed\n");
        return FALSE;
    }

    // 在建连前通过 mysql_options 配置字符集和连接超时
    mysql_options(conn, MYSQL_SET_CHARSET_NAME, "utf8mb4");
    unsigned int timeout = 5;
    mysql_options(conn, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);

    if (!mysql_real_connect(conn, m_server.c_str(), m_user.c_str(),
                            m_password.c_str(), m_database.c_str(), 0, NULL, 0))
    {
        fprintf(stderr, "mysql_real_connect failed: %s\n", mysql_error(conn));
        mysql_close(conn);
        conn = NULL;
        return FALSE;
    }

    // 建连成功后再次确认客户端字符集
    mysql_set_character_set(conn, "utf8mb4");
    return TRUE;
}

int CMysql::EnsureConnected()
{
    if (conn == NULL)
    {
        return ConnectInternal();
    }
    if (mysql_ping(conn) != 0)
    {
        fprintf(stderr, "mysql_ping failed (%s), reconnecting...\n", mysql_error(conn));
        return ConnectInternal();
    }
    return TRUE;
}

int CMysql::ConnectMysql(const char* server, const char* user, const char* password, const char* database)
{
    if (!server || !user || !password || !database)
    {
        return FALSE;
    }

    pthread_mutex_lock(&m_lock);
    m_server = server;
    m_user = user;
    m_password = password;
    m_database = database;
    int ret = ConnectInternal();
    pthread_mutex_unlock(&m_lock);
    return ret;
}

int CMysql::SelectMysql(const char* szSql, int nColumn, list<string>& lst)
{
    if (!szSql || nColumn <= 0)
    {
        return FALSE;
    }

    MYSQL_RES *results = NULL;

    pthread_mutex_lock(&m_lock);

    if (!EnsureConnected())
    {
        pthread_mutex_unlock(&m_lock);
        return FALSE;
    }

    if (mysql_query(conn, szSql))
    {
        unsigned int err = mysql_errno(conn);
        // 2006: MySQL server has gone away, 2013: Lost connection during query
        if ((err == 2006 || err == 2013) && ConnectInternal())
        {
            if (mysql_query(conn, szSql))
            {
                fprintf(stderr, "SelectMysql retry failed: %s | sql: %s\n", mysql_error(conn), szSql);
                pthread_mutex_unlock(&m_lock);
                return FALSE;
            }
        }
        else
        {
            fprintf(stderr, "SelectMysql failed: %s | sql: %s\n", mysql_error(conn), szSql);
            pthread_mutex_unlock(&m_lock);
            return FALSE;
        }
    }

    results = mysql_store_result(conn);
    pthread_mutex_unlock(&m_lock);

    if (NULL == results)
    {
        return FALSE;
    }

    MYSQL_ROW record;
    while ((record = mysql_fetch_row(results)))
    {
        for (int i = 0; i < nColumn; i++)
        {
            lst.push_back(record[i] ? record[i] : "");
        }
    }

    // 释放结果集，避免每次查询发生内存泄漏
    mysql_free_result(results);
    return TRUE;
}

int CMysql::UpdataMysql(const char *szsql)
{
    if (!szsql)
    {
        return FALSE;
    }

    pthread_mutex_lock(&m_lock);

    if (!EnsureConnected())
    {
        pthread_mutex_unlock(&m_lock);
        return FALSE;
    }

    if (mysql_query(conn, szsql))
    {
        unsigned int err = mysql_errno(conn);
        if ((err == 2006 || err == 2013) && ConnectInternal())
        {
            if (mysql_query(conn, szsql))
            {
                fprintf(stderr, "UpdataMysql retry failed: %s | sql: %s\n", mysql_error(conn), szsql);
                pthread_mutex_unlock(&m_lock);
                return FALSE;
            }
        }
        else
        {
            fprintf(stderr, "UpdataMysql failed: %s | sql: %s\n", mysql_error(conn), szsql);
            pthread_mutex_unlock(&m_lock);
            return FALSE;
        }
    }

    pthread_mutex_unlock(&m_lock);
    return TRUE;
}

string CMysql::EscapeString(const char* src, size_t maxLen)
{
    if (!src || maxLen == 0)
    {
        return "";
    }

    size_t len = strnlen(src, maxLen);
    if (len == 0)
    {
        return "";
    }

    pthread_mutex_lock(&m_lock);
    if (EnsureConnected() && conn != NULL)
    {
        vector<char> buf(len * 2 + 1, 0);
        unsigned long escapedLen = mysql_real_escape_string(conn, buf.data(), src, len);
        pthread_mutex_unlock(&m_lock);
        return string(buf.data(), escapedLen);
    }
    pthread_mutex_unlock(&m_lock);

    // 连接不可用时的安全降级转义
    string escaped;
    escaped.reserve(len * 2);
    for (size_t i = 0; i < len; ++i)
    {
        if (src[i] == '\'' || src[i] == '\"' || src[i] == '\\')
        {
            escaped.push_back('\\');
        }
        escaped.push_back(src[i]);
    }
    return escaped;
}

void CMysql::DisConnect()
{
    pthread_mutex_lock(&m_lock);
    if (conn != NULL)
    {
        mysql_close(conn);
        conn = NULL;
    }
    pthread_mutex_unlock(&m_lock);
}
