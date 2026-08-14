/* ioctl 的 Windows 桩实现 —— 见 stub_win/sys/ioctl.h 顶部说明。
 * core_test 只跑 led_prepare / led_build（纯计算），永远不会调到这里；
 * 存在的唯一理由是让链接过得去。真调到了就是自检写错了，所以让它显式失败。 */
#include <errno.h>

int ioctl(int fd, unsigned long request, ...)
{
    (void)fd; (void)request;
    errno = ENOTTY;
    return -1;
}
