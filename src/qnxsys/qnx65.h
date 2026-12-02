/* Minimal QNX 6.5 (NBT Evo, ARMv7 LE) declarations for a freestanding clang build - no QNX SDK.
 * Only what the cluster map player uses. Values: QNX 6.5 io-pkt / libc ABI as used by car-verified code
 * (NBT-AAD's qnx_api_stub.hpp + control.hpp constants, st1ng's kombi.h socket constants and O_NONBLOCK).
 * Opaque types are deliberately OVER-sized (never under-sized), so a wrong guess wastes bytes, never corrupts memory.
 * Every standard header name in this folder just includes this file. */
#ifndef QNX65_MIN_H
#define QNX65_MIN_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef int ssize_t;
typedef int pid_t;
typedef long off_t;
typedef unsigned mode_t;
typedef long time_t;
typedef int clockid_t;
typedef int pthread_t;
typedef struct { int __count; unsigned __owner; unsigned __pad[6]; } pthread_mutex_t; /* QNX sync_t is 8 bytes */
typedef struct { int __count; unsigned __owner; unsigned __pad[6]; } pthread_cond_t;
typedef struct { unsigned __opaque[16]; } pthread_mutexattr_t, pthread_condattr_t, pthread_attr_t;

/* errno */
int *__get_errno_ptr(void);
#define errno (*__get_errno_ptr())
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define EBADF 9
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EBUSY 16
#define EEXIST 17
#define EINVAL 22
#define EPIPE 32
#define ERANGE 34
#define EWOULDBLOCK EAGAIN
#define EINPROGRESS 236
#define ECONNREFUSED 261
#define ETIMEDOUT 260

/* time */
struct timespec { time_t tv_sec; long tv_nsec; };
struct timeval { long tv_sec; long tv_usec; };
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 2
int clock_gettime(clockid_t, struct timespec *);
int nanosleep(const struct timespec *, struct timespec *);

/* string / memory */
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strchr(const char *, int);
char *strcat(char *, const char *);
char *strstr(const char *, const char *);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
char *strerror(int);

/* stdlib */
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
void abort(void) __attribute__((noreturn));
void exit(int) __attribute__((noreturn));
void _exit(int) __attribute__((noreturn));
char *getenv(const char *);
int setenv(const char *, const char *, int);
long strtol(const char *, char **, int);
unsigned long strtoul(const char *, char **, int);
int atoi(const char *);

/* stdio: FILE is opaque; stdout/stderr are not used (fflush(0) flushes all) */
typedef struct _qnx_file FILE;
int printf(const char *, ...);
int fprintf(FILE *, const char *, ...);
int snprintf(char *, size_t, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
int puts(const char *);
int fflush(FILE *);
FILE *fopen(const char *, const char *);
int fclose(FILE *);
int fgetc(FILE *);
size_t fread(void *, size_t, size_t, FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *);
#define EOF (-1)

/* unistd / fcntl */
#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_RDWR 0x0002
#define O_APPEND 0x0008
#define O_NONBLOCK 0x0080
#define O_CREAT 0x0100
#define O_TRUNC 0x0200
#define O_EXCL 0x0400
#define F_GETFL 3
#define F_SETFL 4
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
int open(const char *, int, ...);
int close(int);
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
int fcntl(int, int, ...);
int unlink(const char *);
int rename(const char *, const char *);
int access(const char *, int);
int rmdir(const char *);
int mkdir(const char *, mode_t);
pid_t getpid(void);
int usleep(unsigned);
unsigned sleep(unsigned);
int kill(pid_t, int);
int dup2(int, int);
int fsync(int);

/* signal */
#define SIGHUP 1
#define SIGINT 2
#define SIGKILL 9
#define SIGPIPE 13
#define SIGTERM 15
#define SIG_IGN ((void (*)(int))1)
#define SIG_DFL ((void (*)(int))0)
void (*signal(int, void (*)(int)))(int);
struct sigevent { int __opaque[8]; };

/* poll */
struct pollfd { int fd; short events; short revents; };
#define POLLIN 0x0001
#define POLLRDNORM 0x0001
#define POLLOUT 0x0002
#define POLLERR 0x0020
#define POLLHUP 0x0040
int poll(struct pollfd *, unsigned, int);

/* sockets (QNX 6.5 io-pkt = BSD). These live in libsocket.so.3 - linked as DT_NEEDED. */
typedef unsigned socklen_t;
struct sockaddr { uint8_t sa_len, sa_family; char sa_data[14]; };
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOL_SOCKET 0xffff
#define SO_REUSEADDR 0x0004
#define SO_SNDTIMEO 0x1005
#define SO_RCVTIMEO 0x1006
#define SO_ERROR 0x1007
#define IPPROTO_TCP 6
#define TCP_NODELAY 1
#define MSG_PEEK 0x2
#define MSG_DONTWAIT 0x80
int socket(int, int, int);
int connect(int, const struct sockaddr *, socklen_t);
int bind(int, const struct sockaddr *, socklen_t);
int listen(int, int);
int accept(int, struct sockaddr *, socklen_t *);
int getsockname(int, struct sockaddr *, socklen_t *);
int getpeername(int, struct sockaddr *, socklen_t *);
int getsockopt(int, int, int, void *, socklen_t *);
int setsockopt(int, int, int, const void *, socklen_t);
ssize_t send(int, const void *, size_t, int);
ssize_t recv(int, void *, size_t, int);
ssize_t sendto(int, const void *, size_t, int, const struct sockaddr *, socklen_t);
ssize_t recvfrom(int, void *, size_t, int, struct sockaddr *, socklen_t *);

/* stat: only mkdir is used */
struct stat { unsigned __opaque[32]; };

/* pthread (libc on QNX) */
int pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int pthread_join(pthread_t, void **);
int pthread_detach(pthread_t);
int pthread_mutex_init(pthread_mutex_t *, const pthread_mutexattr_t *);
int pthread_mutex_destroy(pthread_mutex_t *);
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_trylock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);
int pthread_cond_init(pthread_cond_t *, const pthread_condattr_t *);
int pthread_cond_destroy(pthread_cond_t *);
int pthread_cond_signal(pthread_cond_t *);
int pthread_cond_broadcast(pthread_cond_t *);
int pthread_cond_wait(pthread_cond_t *, pthread_mutex_t *);
int pthread_cond_timedwait(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);

/* dlfcn */
#define RTLD_LAZY 0x0001
#define RTLD_NOW 0x0002
#define RTLD_GLOBAL 0x0100
#define RTLD_LOCAL 0x0200
void *dlopen(const char *, int);
void *dlsym(void *, const char *);
int dlclose(void *);
char *dlerror(void);

/* QNX Neutrino kernel / IPC (libc) */
typedef struct iovec { void *iov_base; size_t iov_len; } iov_t;
#define SETIOV(_iov, _addr, _len) ((_iov)->iov_base = (void *)(_addr), (_iov)->iov_len = (_len))
#define _NTO_TIMEOUT_SEND (1 << 4)    /* STATE_SEND = 4 */
#define _NTO_TIMEOUT_REPLY (1 << 6)   /* STATE_REPLY = 6 */
int TimerTimeout(clockid_t, int, const struct sigevent *, const uint64_t *, uint64_t *);
int MsgSendvs_r(int, const iov_t *, int, void *, int);
int name_open(const char *, int);
int name_close(int);

#ifdef __cplusplus
}
#endif
#endif

/* stdout/stderr buffering: the player only calls setvbuf() at start-up; output is flushed with fflush(0). */
#ifndef QNX65_STDIO_EXTRA
#define QNX65_STDIO_EXTRA
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
#define stdout ((FILE *)0)
#define stderr ((FILE *)0)
static inline int setvbuf(FILE *f, char *b, int m, size_t n) { (void)f; (void)b; (void)m; (void)n; return 0; }
#endif
