/* 仅用于在 Windows/mingw 上跑 core_test 的桩。
 *
 * 原项目的自检是在 macOS 上编的 (../ws2812b_spi/stub 那份 spidev.h)，
 * macOS 自带 <sys/ioctl.h> 和 _IOW/_IOR，mingw 两个都没有。
 * 这里补齐它们，好让编码自检能在开发机上直接跑 —— core_test 只做纯计算
 * (led_prepare / led_build)，从不真的下发 ioctl，所以桩实现返回 -1 就够。
 *
 * ⚠ 只给自检用。真正下板的二进制走 zig cc -target aarch64-linux-musl，
 *   用的是 Linux 真头文件，不会碰到这里。
 */
#ifndef _STUB_WIN_IOCTL_H
#define _STUB_WIN_IOCTL_H

/* Linux/BSD 的 ioctl 编号宏。数值本身对自检无意义（不下发），
 * 但 spidev.h 里的 SPI_IOC_* 要靠它们展开才能编过。 */
#define _IOC_NRBITS     8
#define _IOC_TYPEBITS   8
#define _IOC_SIZEBITS   14
#define _IOC_DIRBITS    2

#define _IOC_NRSHIFT    0
#define _IOC_TYPESHIFT  (_IOC_NRSHIFT + _IOC_NRBITS)
#define _IOC_SIZESHIFT  (_IOC_TYPESHIFT + _IOC_TYPEBITS)
#define _IOC_DIRSHIFT   (_IOC_SIZESHIFT + _IOC_SIZEBITS)

#define _IOC_NONE   0U
#define _IOC_WRITE  1U
#define _IOC_READ   2U

#define _IOC(dir,type,nr,size) \
    (((dir)  << _IOC_DIRSHIFT)  | ((type) << _IOC_TYPESHIFT) | \
     ((nr)   << _IOC_NRSHIFT)   | ((size) << _IOC_SIZESHIFT))

#define _IO(type,nr)        _IOC(_IOC_NONE,  (type), (nr), 0)
#define _IOR(type,nr,sz)    _IOC(_IOC_READ,  (type), (nr), sizeof(sz))
#define _IOW(type,nr,sz)    _IOC(_IOC_WRITE, (type), (nr), sizeof(sz))

/* 桩: 永远失败。core_test 不走这条路径，链接需要它有个定义而已。
 * 定义在 stub_win/ioctl_stub.c。 */
int ioctl(int fd, unsigned long request, ...);

#endif
