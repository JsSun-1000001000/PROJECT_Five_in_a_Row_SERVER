#ifndef _THREADPOOL_H
#define _THREADPOOL_H
#include "packdef.h"


typedef struct
{
    void * (*task)(void*);
    void * arg;
} task_t;

typedef struct STRU_POOL_T
{
    STRU_POOL_T(int max, int min, int que_max);
    ~STRU_POOL_T();
    int thread_max;
    int thread_min;
    int thread_alive;
    int thread_busy;
    int thread_shutdown;
    int thread_wait;
    int queue_max;
    int queue_cur;
    int queue_front;
    int queue_rear;
    pthread_cond_t not_full;
    pthread_cond_t not_empty;
    pthread_mutex_t lock;
    task_t * queue_task;
    pthread_t *tids;
    pthread_t manager_tid;
} pool_t;

class thread_pool
{
public:
    thread_pool() : m_pool(NULL) {}
    ~thread_pool() { pool_destroy(); }

    bool Pool_create(int max, int min, int que_max);
    void pool_destroy();
    int Producer_add(void *(*task)(void*), void *arg);
    static void * Custom(void *arg);
    static void * Manager(void *arg);

    static int if_thread_alive(pthread_t tid);
private:
    pool_t * m_pool;
};

#endif
