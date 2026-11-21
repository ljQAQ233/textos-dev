# TextOS

这是一个 Uefi 引导的 x64 操作系统项目, 同时支持 multiboot.

- Boot : SigmaBoot
- Opearting System : TextOS

---

- [GitHub | ljQAQ233](https://github.com/ljQAQ233)
- [Bilibili | maouai233](https://space.bilibili.com/503518259)

在B站不定期更新, 有错误什么的请提交 **issue / PR** , 谢谢! 学生党, 更新慢.

# feats

- 较为完备的文档
  - [索引](./docs/bili.md)
  - 注释

- [x] uefi
  - [x] debug support
  - [x] bmp display
  - [x] configuration
  - [x] memory map
  - [x] resolution set
  - [x] elf loader
  - [x] boot arguments
  - [ ] cmd line args
- [x] multiboot
  - [x] cmd line args
- [ ] multiboot2

---

- 内存管理
  - [x] 物理内存管理
  - [ ] 虚拟内存管理
    - [ ] mmap
      - [x] 懒加载
      - [x] 写时复制
  - [x] 内核堆内存管理
  - [x] 内核重映射

- 任务管理
  - [x] 信号

- 可执行程序
  - [x] ELF 加载
  - [x] ELF 动态链接

- 系统调用
  - [`bits/syscall.h`](src/include/bits/syscall.h)
  - TODOS
    - [x] **readlink**
    - [ ] **rmdir**
    - [ ] **add sockfs**
    - [ ] rename
    - [ ] pselect
    - [x] select
    - [x] poll

- 设备驱动
  - [x] event
    - [x] keyboard
    - [x] mouse
    - [x] 文件抽象
  - [x] 串口输出 (COM1 ~ COM4)
  - [x] QEMU debugcon
  - [x] 控制台
    - [x] CSI
  - [ ] tty
    - [x] simple tty driver
    - [x] console
    - [x] tty
    - [x] tty1
    - [x] ttySx
    - [ ] ptmx
  - [x] RTC 时钟
  - [x] PS/2 键盘
  - [x] IDE 硬盘
  - [ ] AHCI / SATA
    - [x] detect
  - [x] E1000 网卡
  - [ ] RTL8139 网卡
  - [x] FPU 协处理器
  - 虚拟设备
    - [ ] mem
    - [x] zero
    - [x] null
    - [x] full
    - [ ] port
  - [x] acpi / lai
  - pci
    - [x] INTX 传统中断
    - [x] MSI 中断 (test needed)

- 文件系统
  - [x] pipe
  - [x] fat32
  - [ ] minix
    - [x] minix1
    - [ ] minix2
    - [x] minix3
  - [ ] iso9660
  - [x] procfs
  - [x] tmpfs
  - [ ] qemu_fw_cfg

- 网络接口
  - [x] ethernet
  - [x] arp
  - [x] ipv4
  - [x] icmp
  - [x] udp (incompleted)
  - [x] tcp (incompleted)
  - [x] dns (标准库提供 / `app/dns.c`)
  - [ ] unix socket
  - socket
    - `textos/net/socket.h`

- 图形化
  - [x] lvgl
    - [x] framebuffer
    - [x] mouse
    - [x] keyboard
  - [ ] x11 (maybe?)
  
- 多任务
  - [x] percpu (mycpu)
  - [ ] clone
  - [ ] tls

- 用户态
  - [ ] sudo
  - [ ] ptrace
    - [ ] some!

## 关于用户态

- **用户名**: `local`
- **密码**: `local`

---

> - app 大多可以直接在 linux 上运行
>   - ~~因为刚开始我直接把 linux 的 syscall number 搬过来了~~ (二进制兼容)
> - app 使用自制的 C library, wrapper 提供 amd64 linux 上的系统调用兼容
>   - 但是, 理论上可以实现任意架构 / 系统 wrapper 来原生运行

# 目录结构

> 与一般的目录结构大不相同...

现在就很相同了 [why](docs/history.md)

```
├── build/ 构建输出
├── docs/  文档
├── src/   源码
│   ├── app/      用户程序
│   │   ├── libc/ 不标准库
│   │   ├── libm/ 数学库 openlibm
│   │   ├── lvgl/ 图形化
│   │   └── test/ 测试用例
│   ├── base/     开发资源
│   ├── boot/     引导程序
│   ├── config/   构建配置
│   ├── include/  头文件
│   ├── kernel/   内核源码
│   ├── resource/ 用户资源
│   └── utils/    好用的东西
├── test/ 实验室
├── LICENSE
└── README.md
```

---

使用 Makefile 硬构强力驱动 /doge [make](#make)

# make

- 运行
  - `make -C src qemu` -> running on Qemu
  - `make -C src qemug` -> start kernel debugging
  - `make -C src qemubg` -> start uefi debugging
  - `make -C src compile_commands.json` -> AutoGen compile-database

- 固件
  - `make -C src ovmf`
  - `make -C src ovmf-debug`
  - `make -C src ovmf-noopt`

- 子模块用法
  - [make/subdir.md](docs/misc/make/subdir.md)

---

- `QEMU_HOME`
- `QEMU_GPY` - false -> 不显示Qemu图形化窗口
- `QEMU_MEM` - 内存大小默认 64M
- `QEMU_LOG` - QEMU 日志输出到哪?
- `BOOT_MODE`
  - `emulti` - `-kernel` 加载 内核 直接启动
  - `efi` - UEFI / OVMF 环境启动

# 学习 / 开发此项目

## 初始化

## git

使用本仓库:

```shell
git clone https://github.com/ljqaq233/textos-pre
```

edk2, lvgl 等子模块也必须要克隆:

```shell
git submodule update --init --progress
```

edk2 编译依赖: 见 [OSDev](https://wiki.osdev.org/EDK2)

## compile_commands.json

本项目使用 bear + make 进行 `compile_commands.json` 的构建

```
# archlinux
sudo pacman -S bear
```

```shell
make -C src compile_commands.json
```

将 `compile_commands.json`添加到配置中. VSCode 可以配置`includePath`

## NixOS

```shell
nix develop
```

即可在 shell 环境中编译项目

如果有 `nix-direnv`, `direnv allow` 即可

# 参考软件版本

- 内建提供
   - EDKII - vUDK2018
- 个人配置
   - GCC - `gcc 15.2.0`
   - GDB - `gdb 17.1` (with `expat`)
   - QEMU - `QEMU emulator version 10.2.1`

# 参考资料

## 文档

- docs
  - [Intel® 64 and IA-32 Architectures Software Developer’s Manual](https://www.intel.cn/content/www/cn/zh/developer/articles/technical/intel-sdm.html)
  - [Unified Extensible Firmware Interface (UEFI) Specification Version 2.9 March 2021](https://uefi.org/specifications)

**注: Uefi文档与当前版本有出入**

## 网站

- [osdev](https://wiki.osdev.org)

## 项目

> 原 [预发布仓库](https://github.com/ljQAQ233/textos-pre) 旨在提前原来的 bilibili 同步仓库 (也就是这一个仓库) 进行提交, 已经被 archive, 因为只有这一个仓库会受到大家的点击 (大概是我将连接放在前面的缘故...) -- 2025/08/03

- OS
  - <https://github.com/Jimx-/lyos/>
  - <https://github.com/klange/toaruos>
  - <https://github.com/Minep/lunaix-os>
  - <https://github.com/stevenbaby/onix>

- UEFI
  - <https://gitee.com/tanyugang/UEFI>
  - <https://github.dev/aar10n/osdev>
  - <https://gitee.com/luobing4365/uefi-practical-programming>

## 视频

- [ 踌躇月光 | 操作系统实现 ](https://space.bilibili.com/491131440/channel/collectiondetail?sid=146887)
- [ Lunaixsky | 从零开始自制操作系统 ](https://space.bilibili.com/12995787/channel/collectiondetail?sid=196337)

# 其他

## git commit format

遵循 [Conventional Commits](https://www.conventionalcommits.org)

scope 规则:
- 可以看懂即可, 尽量有层次
- 内核直接点明模块即可
- 用户程序 - app/ 前缀
- 引导程序 - boot/ 前缀
- 只改头文件的, 写出路径
- 不能归类可以用 chore

<details>
<summary>本项目曾用格式</summary>

> 这个我早就想要改掉了

```
[doc|fix|update|bili] (details)
```

**自 2026-05-05 起正式弃用**

</details>

## github actions

构建项目, 生成 root.tar.gz .其 **artifacts** 用来作为 [mkroot](https://github.com/ljQAQ233/mkroot) 拉取源

每个月月初, 也就是 一号 构建一次. 前提是打上 tag:

```shell
git tag buildable-$(date '+%Y%m%d')
```

将会用来作为一个 最新构建的源码树. <strike> 对, 我不能乱打, 因为我不确定我什么时候一个不注意改了什么东西, 系统就启动不了 </strike> `\(＠￣￢￣＠)/`

## AI 使用

代码 **大多** 为本人亲自编写, 由 agent 编写的会标注 **模型名称**

合理使用 agent, plz.

# LICENSE

[MIT License](./LICENSE)
