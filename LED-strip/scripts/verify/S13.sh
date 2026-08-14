#!/usr/bin/env bash
# verify/S13.sh · 脚本从零到灯亮 + App 端到端 + 看门狗机检 + 启动挂机采样
#
# NEEDS-BOARD
# NEEDS-HUMAN
# DESTRUCTIVE
#
# ⚠⚠ **本脚本第一件事是 `adb reboot`，会重启板子。** 2026-08-10 就是这样被
#    `bash scripts/check.sh`（无参数，跑全表）无意中触发过一次 —— 从那以后 check.sh
#    不再自动跑带 DESTRUCTIVE 标记的步骤，只有点名才跑。别把这个标记删了。
#
# ⚠⚠ 本脚本的**上板部分 2026-08-10 未实跑**（只验证了它确实会 reboot）。
#    S13 开工第一件事是跑它、把真实输出贴进 09 施工日志、对不上就当场改本文件。
#
# ⚠⚠ **2026-08-13 · S13 开工前通读发现三处编排缺陷，两条判据按原样跑必红。**
#    都是「按散文推演转写、从没跑过」的产物。改动只涉及**动作顺序 / 等待时间 / 人眼提示**,
#    **七行 `# EXPECT` 一个字没动**（判据没放宽，是把够不着的判据变成够得着）：
#
#    ⑴ **`q3_differ=1` 原本不可能达成 —— 缺人机窗口。** `UiState` 默认 `on=false`、
#       `effect=BREATHE`，且 App 起来**不主动推场景**（`LedViewModel.init` 只有 conn 订阅
#       和每分钟亮度 tick）。原第 ③ 步 `am start` 后只 `sleep 6` 就取 Q3A，没人点过界面,
#       daemon 就还停在 BOOT 的 `BREATHE(base)`，与 force-stop 后的 Q3B 一模一样。
#       现在给出**足够长且有设备可见提示的窗口**，并要求负责人**结束时停在「常亮灯」**——
#       选「呼吸灯」也是 `BREATHE(base)`，照样红。
#
#    ⑵ **`q4_fx_restored=1` 的前提被原第 ③ 步自己毁掉。** ④ 的注释写「**不重启 App**」,
#       但 ③ 的最后一条是 `am force-stop`，而重连补发靠的是 `LedTransport` 里那个
#       `@Volatile var lastScene`（**进程级内存，force-stop 就没了**），④ 的 `am start`
#       是冷启动、`UiState` 回到 `on=false`，什么都不会推 → Q4 恒为 `BREATHE(base)`。
#       **改法：把 ④ 挪到 force-stop 之前**，顺序变成
#         ③a 选效果取 A → ④ 杀 daemon 再起、**完全不碰 App** → ③b 这才 force-stop 取 B。
#       这样脚本终于和它自己的注释一致。④ 里**故意没有 `am start`**，别「补」回去。
#
#    ⑶ **四句原话里的「常亮白不比 pat 亮」原本没有任何步骤支撑。** 06 §6.3 给的对比法是
#       `scene solid --color 255,255,255` 再跑一次 `pat`、肉眼比前 3 颗（验的是**每像素上限**）,
#       而本脚本从头到尾没有这一段。新增为 ①b，**纯人眼、不产生新判据**
#       （方法论：优先让已有判据量得更准，而不是加判据条数）。
#       ⚠ 白光必须**续命**才停得住（看门狗 3000 ms；S12 实测，见 ../../DECISIONS.md「S12-⑤⑵」）；
#       比对前必须 `pkill` 掉 ledd，否则它和 pat 会抢同一个 SPI 节点。
#
#    ⚠ **人眼提示只有我（跑脚本的）看得见，负责人看不见终端。** 所以每个窗口都锚在
#      **设备上看得见的信号**上（App 弹出来 / 指示器由「未连接」变「已连接」/ 灯灭一下又回来）,
#      开跑前要把这条时间线原样念给负责人。这是 S12 那轮验证过的做法。
#
# ⚠ 用 ./gradlew :app:installDebug，**不要** assembleDebug + 手工 adb install 两段式：
#   构建失败时后者会静默装上 2026-08-06 那个 T7 骨架 APK，界面弹出来会被误判成 S11 已完成。
# ⚠ 开工前先跑 09 §R1 上板清场（旧包名 com.lzmh.leddemo 只差一个字母）。
#
# 机检期望（下面 EXPECT）+ 负责人四句原话（追加进 09 施工日志）：
#   daemon 没起时指示器显示未连接、点按钮不崩；三个效果在界面上点得动；
#   常亮白不比 pat 亮；夜间模式压暗可见。
#
# EXPECT: ^q1_has_output=1$
# EXPECT: ^resumed_ok=1$
# EXPECT: ^fatal=0$
# EXPECT: ^q3_differ=1$
# EXPECT: ^q3b_fx=BREATHE\(base\)$
# EXPECT: ^q4_fx_restored=1$
# EXPECT: ^soak_started=1$

set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
# shellcheck source=../env.sh
. "$ROOT/scripts/env.sh"

PKG=com.lzmh.ledsdemo
sh_() { adb -s "$DEV" shell "$@"; }
fx_of() { sed -n 's/.*fx=\([A-Z]*([a-z]*)\).*/\1/p' <<<"$1" | head -1; }

# ① 重刷/重启后从零到灯亮（/data/local/tmp 会被清空、daemon 不自启）
# ⚠⚠ 2026-08-13 实测：**网络 adb 下 `adb reboot` 必然返回非零**（stderr 打 `error: closed`）——
#    设备在应答之前就把 TCP 连接关了。原来这行写的是 `|| exit 1`，于是**第一条命令就把整个
#    脚本打掉，而板子其实已经重启了**（当场实测：脚本只打了一行 `error: closed` 就退出,
#    `adb devices` 显示 `offline`，正在开机）。这是「按散文推演、从没跑过」的又一处产物。
#    改成忽略返回值，另拿「重启后 uptime 很小」做**正向确认** —— 只 `|| true` 而不确认的话,
#    reboot 真的没发出去也会被当成成功，那才是更坏的静默假绿。
UP_BEFORE=$(adb -s "$DEV" shell 'cat /proc/uptime' 2>/dev/null | awk '{printf "%d", $1+0}')
adb -s "$DEV" reboot >/dev/null 2>&1 || true
sleep 45
# 重连要轮询：开机过程中 `adb devices` 先是 offline，`wait-for-device` 对 TCP 设备
# 不一定自己把 offline 熬成 device，所以显式 connect + 查状态，最长等 150 秒。
for _ in $(seq 1 30); do
    adb connect "$DEV" >/dev/null 2>&1
    [ "$(adb devices | awk -v d="$DEV" '$1==d{print $2}')" = "device" ] && break
    sleep 5
done
adb -s "$DEV" wait-for-device || exit 1
adb -s "$DEV" root >/dev/null 2>&1 || true
sleep 3
adb -s "$DEV" wait-for-device || exit 1
UP_AFTER=$(adb -s "$DEV" shell 'cat /proc/uptime' | tr -d '\r' | awk '{printf "%d", $1+0}')
echo "info_uptime_s=${UP_AFTER}  (重启前 ${UP_BEFORE:-?}s)"
[ "${UP_AFTER:-999999}" -lt 300 ] || {
    echo "板子没有真的重启（uptime=${UP_AFTER}s）—— 第 ① 步的前提不成立，停。"; exit 1; }

SKIP_APP=1 "$ROOT/scripts/run_demo.sh" || exit 1
Q1=$(sh_ '/data/local/tmp/ledcli query' 2>&1)
echo "$Q1"
echo "q1_has_output=$([ -n "$Q1" ] && echo 1 || echo 0)"

# ①b 每像素上限的人眼对比（06 §6.3 原文给的对比法）。**纯人眼，不产生新判据。**
#    run_demo.sh 只 push ledd/ledcli，pat 那个二进制要自己补推 —— 别指望 /data/local/tmp
#    里还留着 S12 推的那个（普通重启确实留得住，但整机刷机不留，不该建这种隐性依赖）。
adb -s "$DEV" push "$ROOT/ws2812b_spi/ws2812b_rk3576" /data/local/tmp/ >/dev/null || exit 1
sh_ 'chmod 755 /data/local/tmp/ws2812b_rk3576'
echo "--- 人眼 A-1：整条应变「白」，约 8 秒（看门狗 3000 ms，所以每 2 秒续发一次）---"
for _ in 1 2 3 4; do sh_ '/data/local/tmp/ledcli scene solid --color 255,255,255'; sleep 2; done
echo "--- 人眼 A-2：切回 pat，比「刚才那条白」和「前 3 颗纯红/绿/蓝」谁更亮 ---"
sh_ 'pkill -f "/data/local/tmp/led[d]"' || true        # 不杀的话它和 pat 抢同一个 SPI 节点
sleep 1
sh_ "/data/local/tmp/ws2812b_rk3576 $SPIDEV 10 n8 pat"
sleep 8

# ② 装 App 并起界面。daemon 此刻已被 ①b 杀掉，正合本步要验的
#    「daemon 不在时 App 不崩、指示器显示未连接」。
(cd "$ROOT/demo_app" && ./gradlew :app:installDebug --console=plain) || exit 1
sh_ 'pkill -f "/data/local/tmp/led[d]"' || true
sh_ "logcat -c"
sh_ "am start -n $PKG/.MainActivity" >/dev/null || exit 1
echo "--- 人眼 B：App 已弹出，指示器应显示「未连接」；随便点开关/三个效果/滑块，约 20 秒 ---"
# 20 秒不只是给人点的时间 —— fatal= 是在这之后才读 logcat 的，所以点出来的崩溃也算进去。
sleep 20
RESUMED=$(sh_ 'dumpsys activity activities' | grep -m1 ResumedActivity)
echo "$RESUMED"
echo "resumed_ok=$(grep -c "$PKG/.MainActivity" <<<"$RESUMED" | tr -d ' ')"
echo "fatal=$(sh_ 'logcat -d -s AndroidRuntime:E' | grep -c 'FATAL EXCEPTION' | tr -d ' ')"

# ③a 起 daemon → App 自动重连（不必重启 App，06 §6.2 末条）→ 负责人在界面上选效果 → 取 A
sh_ "setsid /data/local/tmp/ledd --abstract ledd --dev $SPIDEV \
     --leds 10 --enc n8 --layout strip </dev/null >/data/local/tmp/ledd.log 2>&1 &"
sleep 1
sh_ "am start -n $PKG/.MainActivity" >/dev/null
echo "--- 人眼 C：指示器应**自动**变「已连接 · 10 颗 · n8」（不必重启 App）。约 40 秒自由操作："
echo "        打开「灯带」开关 → 三个效果各点一遍 → 「夜间模式」拨开看压暗、再拨回 →"
echo "        **最后停在「常亮灯」，然后手离开界面** —— 脚本会自己确认你停手了再往下走。"
sleep 40
# ⚠⚠ 2026-08-13 第一次实跑：原来这里是「盲等 40 秒直接取样」，取到的是 BREATHE(base)——
#    负责人开着开关、但最后停在「呼吸灯」上，而**呼吸灯与看门狗回落态同名**,
#    于是 q3_differ=0。更糟的是 **q4_fx_restored 那次是白拿的**：A 恰好等于回落值,
#    「daemon 重起后 fx == A」两边同值，判据绿得没有意义 ——
#    这正是本项目咬过五次的「等于某个固定值的判据要配对照」。
#    改法：**不再盲等，改成轮询到「A 确实不是回落值」为止**（最多再等 60 秒）。
#    这不是放宽 —— 回落这件事由 q3b_fx 独立量着，本轮询只保证「取样时人已经操作完了」,
#    而且它顺带让 q4_fx_restored 变成一条**真的**判据（A 不再等于回落值）。
#    轮询放在自由操作窗口**之后**，不能放在前面：否则会在负责人还在翻效果时就把 A 定死。
#
# ⚠⚠ 第二次实跑又红了一次，**这一版轮询还不够**：40 秒一到就取样，那一刻负责人还停在
#    「跑马灯」（q3a_fx=COMET(base)），他随后才切到「常亮灯」，而那一下落在了第 ④ 步
#    「别碰界面」的 8 秒里 → Q4 读到 SOLID(base)、q4_fx_restored=0。
#    **根因是「等够时间」根本不等于「人已经停手」。** 改成判定**稳定**：
#    连续三次读数（间隔 2 秒，≈5 秒）都是同一个非回落值，才认定 A。最长再等 90 秒。
#    这仍然只是取样时机，判据一个字没动 —— 而且它把「A 是人最终选定的那个」这件事
#    从「靠负责人踩准节拍」变成了脚本自己能确认的事。
STABLE=0; PREV=""
for _ in $(seq 1 45); do
    Q3A=$(sh_ '/data/local/tmp/ledcli query' 2>&1)
    A=$(fx_of "$Q3A")
    if [ -n "$A" ] && [ "$A" != "BREATHE(base)" ] && [ "$A" = "$PREV" ]; then
        STABLE=$((STABLE + 1))
        [ "$STABLE" -ge 2 ] && break
    else
        STABLE=0
    fi
    PREV="$A"
    sleep 2
done
echo "$Q3A"
echo "q3a_fx=$A"
[ "$A" = "BREATHE(base)" ] && echo "  ⚠ 轮询超时：界面停在「呼吸灯」或开关没开 —— 它与回落态同名，q3_differ 必然为 0。"

# ④ daemon 被杀重起后，**不重启 App**，fx 应自动回到界面选中的效果（LedTransport 重连补发）
# ⚠ 本步**刻意没有 `am start`**，别「补」回去：补发靠 LedTransport 里的 lastScene,
#   那是**进程级内存**，重启 App 等于亲手把被测对象清掉。原脚本把本步放在 force-stop 之后,
#   踩的正是这个（2026-08-13 开工前通读发现，见文件头 ⑵）。
sh_ 'pkill -f "/data/local/tmp/led[d]"' || true
sleep 1
sh_ "setsid /data/local/tmp/ledd --abstract ledd --dev $SPIDEV \
     --leds 10 --enc n8 --layout strip </dev/null >>/data/local/tmp/ledd.log 2>&1 &"
echo "--- 人眼 D：灯会灭一下、然后**自己**回到「常亮」——这 8 秒里别碰界面 ---"
sleep 8      # 重连退避 200 ms 起翻倍、上限 5 s（LedTransport），8 秒够走完补发 + QUERY
Q4=$(sh_ '/data/local/tmp/ledcli query' 2>&1); echo "$Q4"
echo "q4_fx_restored=$([ "$(fx_of "$Q4")" = "$A" ] && echo 1 || echo 0)"

# ③b 这才 force-stop：喂狗的 PING（每秒一条）停了 → 3 秒后回落 boot_scene
sh_ "am force-stop $PKG"
echo "--- 人眼 E：App 退出，灯应在 3 秒内回到**很暗的橙色呼吸**（BOOT 场景，brightness 20）---"
sleep 4
Q3B=$(sh_ '/data/local/tmp/ledcli query' 2>&1); echo "$Q3B"
B=$(fx_of "$Q3B")
echo "q3b_fx=$B"
echo "q3_differ=$([ -n "$A" ] && [ "$A" != "$B" ] && echo 1 || echo 0)"

# ⑤ 起后台 RSS 采样，S15 回来收（前台 sleep 1800 会超 Bash 工具 10 分钟上限，别那么写）
# ⚠ A-7 · 2026-08-12：**采样前必须先删掉旧 soak.log。** 下面用的是 `>>` 追加，而
#   /data/local/tmp 在**重启后仍然存在**（只有整机固件升级才清）—— 本脚本第 ① 步自己就
#   `adb reboot`，S13 重跑一次就会把两段接在一起。S15 用 head -1 / tail -1 / wc -l 读，
#   两段各 15 分钟会凑成 soak_lines=30、rss_ok 跨断口比较，**判据全绿而「daemon 活满
#   30 分钟没死」是假的**。S15 那边另加了 gap_ok / same_boot 两条兜底，这里先断了源头。
# ⚠⚠ 2026-08-13 · S13 首次实跑抓到两个问题，都会让 30 分钟挂机白挂：
#
#  ⑴ **这块板的 toybox `ps -o rss= -p <pid>` 会先打一行空表头再打值**（实测输出是
#     一行全空格 + 一行 `   120`）。于是 `echo "$(date +%s) $(ps …)"` 把两行都吃进去,
#     soak.log 变成「`<时间戳> <空>`」+「`   120`」**两行**。后果：S15 的 `rss_ok` 取首行
#     第 2 列拿到空 → 必红；`gap_ok` 会把 `120` 当时间戳、算出巨大负差 → 也必红。
#     修法：`| tr -dc 0-9` 把表头、空格、换行一起吃掉，一个样本稳定一行。
#     ⚠ 而 `soak_started=1` **只数行数**，坏数据照样绿 —— 它保证不了数据可用,
#       别把它当「采样正常」的证据（本项目第六次遇到「判据绿了但没量到东西」）。
#
#  ⑵ **原来不杀旧采样进程。** 下面是 `>>` 追加 + `rm -f`：旧采样持有的是已被 unlink 的
#     inode，写进去看不见，但**进程会一直活着、每 60 秒醒一次，直到板子重启**。
#     S13 每重跑一次就多留一个 —— 正是 ../../DECISIONS.md「审查-1」那个
#     「三个探针活了 18 小时、写了 1.0 GB」的形态。先 pkill 再起。
#     模式里用字符类，免得 pkill 打到自己那条命令行（同 run_demo.sh 2026-08-13 那处）。
sh_ 'pkill -f "pidof led[d]"' || true
sh_ 'rm -f /data/local/tmp/soak.log'
sh_ "(setsid sh -c 'P=\$(pidof ledd); while :; do echo \"\$(date +%s) \$(ps -o rss= -p \$P | tr -dc 0-9)\"; sleep 60; done' >>/data/local/tmp/soak.log 2>&1 &)"
sleep 2
echo "soak_started=$(sh_ 'wc -l < /data/local/tmp/soak.log' | tr -d ' \r' | awk '{print ($1>=1)?1:0}')"
# 诊断（不是判据）：把首个样本原样打出来，好让人一眼看出 RSS 那列到底有没有值。
# S15 判读要用它，10-步骤卡 S13「中断收尾」明写「开始时间与首个 RSS 必须进账本」。
echo "info_soak_first=$(sh_ 'head -1 /data/local/tmp/soak.log' | tr -d '\r')"
