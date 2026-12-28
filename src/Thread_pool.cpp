#include <Thread_pool.h>
#include "packdef.h"

/* 自定义线程池结构体 */
STRU_POOL_T::STRU_POOL_T(int max, int min, int que_max)
{
    // 初始化标志
    this->thread_max = max;         // 最大线程数
    this->thread_min = min;         // 最小线程数
    this->thread_alive = 0;         // 存活的线程数(初始为 0)
    this->thread_busy = 0;          // 忙碌的线程数(初始为 0)
    this->thread_shutdown = TRUE;   // 线程池运行状态(TRUE 表示运行中，FALSE 表示已关闭)
    this->thread_wait = 0;          // 需要等待关闭的线程数(初始为 0)
    this->queue_max = que_max;      // 任务队列所能容纳的最大任务数
    this->queue_cur = 0;            // 当前任务队列中的任务数(初始为 0)
    this->queue_front = 0;          // 队列写指针(初始为 0)
    this->queue_rear = 0;           // 队列读指针(初始为 0)
    this->manager_tid = 0;

    // 初始化互斥锁 条件变量
    if (pthread_cond_init(&this->not_full, NULL) != 0 ||
        pthread_cond_init(&this->not_empty, NULL) != 0 ||
        pthread_mutex_init(&this->lock, NULL) != 0)
    {
        err_str("init cond or mutex error:", -1);
    }
    // 初始化线程数组
    if ((this->tids = (pthread_t*)malloc(sizeof(pthread_t) * max)) == NULL)
    {
        err_str("malloc tids error:", -1);
    }
    bzero(this->tids, sizeof(pthread_t) * max);
    // 初始化任务队列
    if ((this->queue_task = (task_t*)malloc(sizeof(task_t) * que_max)) == NULL)
    {
        err_str("malloc task queue error:", -1);
    }
}

STRU_POOL_T::~STRU_POOL_T()
{
    pthread_cond_destroy(&this->not_full);
    pthread_cond_destroy(&this->not_empty);
    pthread_mutex_destroy(&this->lock);
    if (this->tids)
    {
        free(this->tids);
        this->tids = NULL;
    }
    if (this->queue_task)
    {
        free(this->queue_task);
        this->queue_task = NULL;
    }
}

/* 检查线程是否存活 */
int thread_pool::if_thread_alive(pthread_t tid)
{
    if (tid == 0)
    {
        return FALSE;
    }
    // pthread_kill 失败时直接返回错误码（如 ESRCH），并不返回 -1 也不设置 errno
    int ret = pthread_kill(tid, 0);
    if (ret == ESRCH)
    {
        return FALSE;
    }
    return TRUE;
}

/* 创建线程池 */
bool thread_pool::Pool_create(int max, int min, int que_max)
{
    if (min <= 0 || max < min || que_max <= 0)
    {
        return false;
    }

    m_pool = new STRU_POOL_T(max, min, que_max);

    // 工作线程设为分离态，退出时由系统自动回收线程栈，避免僵尸线程泄漏内存
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

    int err = 0;
    for (int i = 0; i < min; i++)
    {
        if ((err = pthread_create(&m_pool->tids[i], &attr, Custom, (void*)m_pool)) != 0)
        {
            printf("create custom error:%s\n", strerror(err));
            pthread_attr_destroy(&attr);
            return false;
        }
        pthread_mutex_lock(&m_pool->lock);
        ++(m_pool->thread_alive);
        pthread_mutex_unlock(&m_pool->lock);
    }
    pthread_attr_destroy(&attr);

    if ((err = pthread_create(&(m_pool->manager_tid), NULL, Manager, (void*)m_pool)) != 0)
    {
        printf("create manager error:%s\n", strerror(err));
        return false;
    }
    return true;
}

/* 销毁线程池 */
void thread_pool::pool_destroy()
{
    if (!m_pool)
    {
        return;
    }

    pthread_mutex_lock(&m_pool->lock);
    m_pool->thread_shutdown = FALSE;
    pthread_cond_broadcast(&m_pool->not_empty);
    pthread_cond_broadcast(&m_pool->not_full);
    pthread_mutex_unlock(&m_pool->lock);

    if (m_pool->manager_tid != 0)
    {
        pthread_join(m_pool->manager_tid, NULL);
        m_pool->manager_tid = 0;
    }

    // 等待分离态工作线程安全退出（最多等待约 2 秒）
    for (int i = 0; i < 200; ++i)
    {
        pthread_mutex_lock(&m_pool->lock);
        int alive = m_pool->thread_alive;
        if (alive > 0)
        {
            pthread_cond_broadcast(&m_pool->not_empty);
        }
        pthread_mutex_unlock(&m_pool->lock);
        if (alive <= 0)
        {
            break;
        }
        usleep(10000);
    }

    delete m_pool;
    m_pool = NULL;
}

/* 添加任务 生产者 */
int thread_pool::Producer_add(void *(*task)(void *arg), void *arg)
{
    if (!m_pool || !task)
    {
        return -1;
    }

    pthread_mutex_lock(&m_pool->lock);
    while (m_pool->queue_cur == m_pool->queue_max && m_pool->thread_shutdown)
    {
        pthread_cond_wait(&m_pool->not_full, &m_pool->lock);
    }
    if (!m_pool->thread_shutdown)
    {
        pthread_mutex_unlock(&m_pool->lock);
        return -1;
    }

    m_pool->queue_task[m_pool->queue_front].task = task;
    m_pool->queue_task[m_pool->queue_front].arg = arg;
    m_pool->queue_front = (m_pool->queue_front + 1) % m_pool->queue_max;
    ++(m_pool->queue_cur);

    pthread_cond_signal(&m_pool->not_empty);
    pthread_mutex_unlock(&m_pool->lock);
    return 0;
}

/* 工作线程函数 消费者 */
void * thread_pool::Custom(void * arg)
{
    pool_t * p = (pool_t*)arg;
    task_t task;
    while (1)
    {
        pthread_mutex_lock(&p->lock);
        // 仅在队列为空、未关闭且无需缩容退出时阻塞等待
        while (p->queue_cur == 0 && p->thread_shutdown &&
               !(p->thread_wait > 0 && p->thread_alive > p->thread_min))
        {
            pthread_cond_wait(&p->not_empty, &p->lock);
        }
        if (!p->thread_shutdown)
        {
            --(p->thread_alive);
            pthread_mutex_unlock(&p->lock);
            pthread_exit(NULL);
        }
        if (p->thread_wait > 0 && p->thread_alive > p->thread_min)
        {
            --(p->thread_wait);
            --(p->thread_alive);
            pthread_mutex_unlock(&p->lock);
            pthread_exit(NULL);
        }
        if (p->queue_cur == 0)
        {
            pthread_mutex_unlock(&p->lock);
            continue;
        }

        // 取出任务
        task.task = p->queue_task[p->queue_rear].task;
        task.arg = p->queue_task[p->queue_rear].arg;
        p->queue_rear = (p->queue_rear + 1) % p->queue_max;
        --(p->queue_cur);
        pthread_cond_signal(&p->not_full);
        ++(p->thread_busy);
        pthread_mutex_unlock(&p->lock);

        // 执行核心工作
        (*task.task)(task.arg);

        pthread_mutex_lock(&p->lock);
        --(p->thread_busy);
        pthread_mutex_unlock(&p->lock);
    }
    return NULL;
}

/* 线程池管理线程函数 */
void *thread_pool::Manager(void *arg)
{
    pool_t * p = (pool_t *)arg;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

    while (1)
    {
        pthread_mutex_lock(&p->lock);
        if (!p->thread_shutdown)
        {
            pthread_mutex_unlock(&p->lock);
            break;
        }
        int alive = p->thread_alive;
        int busy = p->thread_busy;
        int cur = p->queue_cur;
        pthread_mutex_unlock(&p->lock);

        // 扩容：队列积压超过空闲线程数，或忙碌线程占比 >= 80%，且未达上限（同时保护 alive > 0 防除零）
        if (alive > 0 &&
            (cur > alive - busy || (float)busy / (float)alive * 100.0f >= 80.0f) &&
            alive < p->thread_max)
        {
            int added = 0;
            for (int i = 0; i < p->thread_max && added < p->thread_min; i++)
            {
                pthread_mutex_lock(&p->lock);
                if (p->thread_alive >= p->thread_max)
                {
                    pthread_mutex_unlock(&p->lock);
                    break;
                }
                if (p->tids[i] == 0 || !if_thread_alive(p->tids[i]))
                {
                    if (pthread_create(&p->tids[i], &attr, Custom, (void*)p) == 0)
                    {
                        ++(p->thread_alive);
                        ++added;
                    }
                }
                pthread_mutex_unlock(&p->lock);
            }
        }

        // 缩容：忙碌线程数小于存活线程数的 1/3，且存活线程数大于最小线程数
        if (busy * 2 < alive - busy && alive > p->thread_min)
        {
            pthread_mutex_lock(&p->lock);
            int canExit = p->thread_alive - p->thread_min;
            int exitCount = (canExit < _DEF_COUNT) ? canExit : _DEF_COUNT;
            if (exitCount > 0)
            {
                p->thread_wait = exitCount;
                for (int i = 0; i < exitCount; i++)
                {
                    pthread_cond_signal(&p->not_empty);
                }
            }
            pthread_mutex_unlock(&p->lock);
        }

        // 分段休眠以便销毁时快速响应退出
        for (int s = 0; s < _DEF_TIMEOUT; ++s)
        {
            pthread_mutex_lock(&p->lock);
            int running = p->thread_shutdown;
            pthread_mutex_unlock(&p->lock);
            if (!running)
            {
                break;
            }
            sleep(1);
        }
    }

    pthread_attr_destroy(&attr);
    return NULL;
}
