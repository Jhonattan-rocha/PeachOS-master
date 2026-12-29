#ifndef PEACHOS_USER_SYS_TIME_H
#define PEACHOS_USER_SYS_TIME_H

/**
 * @file sys/time.h
 * @brief struct timeval (usada em setsockopt(SO_RCVTIMEO)).
 */

#include <stdint.h>

struct timeval
{
    int32_t tv_sec;
    int32_t tv_usec;    /**< 0 a 999999 */
};

#endif
