"""生成软件设计文档使用的三张配图（系统框图、软件流程、继电器接线）。

运行环境：Windows + Pillow，从系统字体目录加载微软雅黑（msyh.ttc / msyhbd.ttc）。
输出固定写到本脚本所在目录的 system_block.png、software_flow.png、relay_wiring.png；
绘图坐标/颜色/文案与 docs/software_design.md 对应，修改配图后应重新渲染并复核文档。
本脚本仅绘制位图，不参与固件编译或运行时逻辑。
"""

from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

# 输出目录取脚本自身位置，不受启动时工作目录影响；字体目录为 Windows 系统默认路径。
OUT_DIR = Path(__file__).resolve().parent
FONT_DIR = Path(r"C:\Windows\Fonts")

# 统一的浅色卡片配色：BG 画布、INK/MUTED 文字、ARROW/SHADOW 线条与阴影，以及各功能域填充/描边。
BG = (247, 250, 252)
INK = (31, 41, 55)
MUTED = (84, 100, 115)
WHITE = (255, 255, 255)
ARROW = (55, 71, 79)
SHADOW = (218, 226, 235)
NAVY = (30, 58, 95)
BLUE = (225, 240, 254)
BLUE_LINE = (59, 130, 246)
GREEN = (231, 247, 236)
GREEN_LINE = (34, 139, 87)
ORANGE = (255, 243, 224)
ORANGE_LINE = (217, 119, 6)
PURPLE = (241, 235, 255)
PURPLE_LINE = (124, 80, 196)


def font(name: str, size: int) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(str(FONT_DIR / name), size)


# 模块导入即加载各层级字体：标题用粗体 msyhbd.ttc，正文用常规 msyh.ttc，尺寸为最终像素字号。
TITLE = font("msyhbd.ttc", 46)
SUBTITLE = font("msyh.ttc", 23)
CARD_TITLE = font("msyhbd.ttc", 30)
CARD_BODY = font("msyh.ttc", 22)
CARD_TITLE_SMALL = font("msyhbd.ttc", 28)
CARD_BODY_SMALL = font("msyh.ttc", 21)
CENTER_TITLE = font("msyhbd.ttc", 35)
CENTER_BODY = font("msyh.ttc", 25)
ARROW_FONT = font("msyhbd.ttc", 20)
FOOTER = font("msyh.ttc", 22)
FLOW_TITLE = font("msyhbd.ttc", 28)
FLOW_BODY = font("msyh.ttc", 25)
FLOW_SMALL = font("msyh.ttc", 22)


# 以下为通用绘图原语：arrowhead 在箭杆末端按单位方向向量和垂直法向量计算三角形三顶点；
# arrow 画折线/两端可选箭头，label 在连线旁画带圆角背景的文字，panel/card 画阴影卡片。
def arrowhead(draw: ImageDraw.ImageDraw, tip, base, color=ARROW, width=4, size=16):
    tx, ty = tip
    bx, by = base
    dx, dy = tx - bx, ty - by
    length = math.hypot(dx, dy)
    if length < 0.01:
        return
    ux, uy = dx / length, dy / length
    px, py = -uy, ux
    p1 = (tx - ux * size + px * size * 0.55, ty - uy * size + py * size * 0.55)
    p2 = (tx - ux * size - px * size * 0.55, ty - uy * size - py * size * 0.55)
    draw.polygon([(tx, ty), p1, p2], fill=color)


def arrow(draw: ImageDraw.ImageDraw, points, color=ARROW, width=4, both=False):
    draw.line(points, fill=color, width=width, joint="curve")
    arrowhead(draw, points[-1], points[-2], color, width)
    if both:
        arrowhead(draw, points[0], points[1], color, width)


def label(draw: ImageDraw.ImageDraw, center, text, text_font=ARROW_FONT):
    box = draw.textbbox((0, 0), text, font=text_font)
    w = box[2] - box[0]
    h = box[3] - box[1]
    x, y = center
    pad_x, pad_y = 9, 4
    draw.rounded_rectangle(
        (x - w / 2 - pad_x, y - h / 2 - pad_y, x + w / 2 + pad_x, y + h / 2 + pad_y),
        radius=8,
        fill=(255, 255, 255),
        outline=(210, 220, 230),
        width=1,
    )
    draw.text((x, y - 1), text, font=text_font, fill=MUTED, anchor="mm")


def panel(draw: ImageDraw.ImageDraw, box, fill, outline, radius=22):
    x0, y0, x1, y1 = box
    draw.rounded_rectangle((x0 + 7, y0 + 7, x1 + 7, y1 + 7), radius=radius, fill=SHADOW)
    draw.rounded_rectangle(box, radius=radius, fill=fill, outline=outline, width=3)


def card(draw: ImageDraw.ImageDraw, box, title, lines, fill, outline,
         title_font=CARD_TITLE, body_font=CARD_BODY, title_color=INK, body_color=INK):
    panel(draw, box, fill, outline)
    x0, y0, x1, y1 = box
    cx = (x0 + x1) / 2
    draw.text((cx, y0 + 34), title, font=title_font, fill=title_color, anchor="mm")
    draw.line((x0 + 26, y0 + 62, x1 - 26, y0 + 62), fill=outline, width=2)
    body = "\n".join(lines)
    draw.multiline_text(
        (cx, y0 + 78),
        body,
        font=body_font,
        fill=body_color,
        anchor="ma",
        align="center",
        spacing=7,
    )


# 图1：1600x1040 系统硬件连接框图。模块卡片和连线均为坐标绘制，不是交互式控件。
def make_system_block():
    img = Image.new("RGB", (1600, 1040), BG)
    d = ImageDraw.Draw(img)

    d.text((800, 46), "SmartDoorLock 系统硬件连接框图", font=TITLE, fill=INK, anchor="mm")
    d.text(
        (800, 102),
        "12V 锂电 + LY03C 电磁锁：继电器 CH1 通过 COM–NO 触点控制 12V 门锁回路",
        font=SUBTITLE,
        fill=MUTED,
        anchor="mm",
    )

    oled_box = (100, 150, 440, 330)
    as608_box = (1160, 150, 1500, 330)
    keypad_box = (100, 410, 440, 590)
    rc522_box = (1160, 410, 1500, 590)
    center_box = (600, 370, 1000, 650)
    relay_box = (210, 760, 590, 940)
    hc06_box = (1010, 760, 1390, 940)

    # Connections are drawn first so their endpoints meet the box borders.
    arrow(d, [(270, 330), (270, 350), (650, 350), (650, 370)], both=True)
    arrow(d, [(1330, 330), (1330, 350), (950, 350), (950, 370)], both=True)
    arrow(d, [(440, 500), (600, 500)])
    arrow(d, [(1160, 500), (1000, 500)], both=True)
    arrow(d, [(700, 650), (700, 710), (400, 710), (400, 760)])
    arrow(d, [(900, 650), (900, 710), (1200, 710), (1200, 760)], both=True)

    label(d, (470, 350), "I2C1")
    label(d, (1130, 350), "USART2")
    label(d, (520, 488), "GPIO")
    label(d, (1080, 488), "SPI1")
    label(d, (550, 702), "PB13")
    label(d, (1045, 702), "USART3")

    card(
        d,
        oled_box,
        "OLED 显示",
        ["SSD1306 / I2C1", "PB6=SCL, PB7=SDA", "3.3V 供电"],
        BLUE,
        BLUE_LINE,
    )
    card(
        d,
        as608_box,
        "AS608 指纹",
        ["USART2: PA2=TX, PA3=RX", "57600 bps", "3.3V 供电"],
        PURPLE,
        PURPLE_LINE,
    )
    card(
        d,
        keypad_box,
        "4×4 矩阵键盘",
        ["行: PA0 / PA1 / PA8 / PB0", "列: PB1 / PB5 / PB8 / PB9", "GPIO 扫描"],
        BLUE,
        BLUE_LINE,
    )
    card(
        d,
        rc522_box,
        "RC522 读卡",
        ["SPI1: PA4=NSS, PA5=SCK", "PA6=MISO, PA7=MOSI", "RST=PB15, 3.3V"],
        BLUE,
        BLUE_LINE,
    )
    card(
        d,
        relay_box,
        "3 路继电器 CH1",
        ["控制: PB13，高电平吸合", "COM–NO 串入 12V 门锁回路", "触点侧与逻辑 5V 隔离"],
        ORANGE,
        ORANGE_LINE,
    )
    card(
        d,
        hc06_box,
        "BLE 蓝牙模块",
        ["广播名 HC-06 · USART3", "PB10=TX, PB11=RX, 9600", "服务 FFE0 / Notify FFE1"],
        GREEN,
        GREEN_LINE,
    )

    panel(d, center_box, NAVY, NAVY, radius=26)
    cx = 800
    d.text((cx, 412), "STM32F103C8T6", font=CENTER_TITLE, fill=WHITE, anchor="mm")
    d.line((635, 445, 965, 445), fill=(155, 178, 205), width=2)
    d.multiline_text(
        (cx, 470),
        "ARM Cortex-M3 @ 72MHz\n64KB Flash / 20KB RAM\n裸机前后台，无 RTOS\nCH1 = 12V 电磁锁执行输出",
        font=CENTER_BODY,
        fill=WHITE,
        anchor="ma",
        align="center",
        spacing=8,
    )

    d.text(
        (800, 986),
        "逻辑供电：USB 5V；OLED / RC522 / AS608 = 3.3V，BLE / 继电器 VCC = 5V；逻辑模块共地。",
        font=FOOTER,
        fill=MUTED,
        anchor="mm",
    )
    d.text(
        (800, 1018),
        "门锁回路：12V 2800mAh 锂电 → CH1 COM–NO → LY03C DC12V 0.4A 电磁锁；与逻辑地独立。",
        font=FOOTER,
        fill=MUTED,
        anchor="mm",
    )

    img.save(OUT_DIR / "system_block.png", dpi=(200, 200))


def flow_box(draw, box, lines, fill, outline, title_font=FLOW_TITLE, body_font=FLOW_BODY):
    panel(draw, box, fill, outline, radius=20)
    x0, y0, x1, y1 = box
    cx = (x0 + x1) / 2
    title = lines[0]
    draw.text((cx, y0 + 30), title, font=title_font, fill=INK, anchor="mm")
    if len(lines) > 1:
        draw.multiline_text(
            (cx, y0 + 60),
            "\n".join(lines[1:]),
            font=body_font,
            fill=INK,
            anchor="ma",
            align="center",
            spacing=6,
        )


# 图2：1500x1900 软件主流程/事件轮询/状态处理/显示与低功耗顺序图；flow_box 绘制圆角步骤框。
def make_software_flow():
    img = Image.new("RGB", (1500, 1900), BG)
    d = ImageDraw.Draw(img)

    d.text((750, 48), "SmartDoorLock 软件主流程", font=TITLE, fill=INK, anchor="mm")
    d.text(
        (750, 104),
        "裸机前后台架构 · 1ms SysTick 时基 · 无 RTOS",
        font=SUBTITLE,
        fill=MUTED,
        anchor="mm",
    )

    start = (600, 150, 900, 230)
    init = (350, 270, 1150, 460)
    app_init = (350, 500, 1150, 690)
    loop = (450, 730, 1050, 870)
    poll = (350, 910, 1150, 1100)
    state = (350, 1140, 1150, 1340)
    display = (350, 1380, 1150, 1520)
    idle = (350, 1560, 1150, 1700)

    # Main vertical flow.
    arrow(d, [(750, 230), (750, 270)])
    arrow(d, [(750, 460), (750, 500)])
    arrow(d, [(750, 690), (750, 730)])
    arrow(d, [(750, 870), (750, 910)])
    arrow(d, [(750, 1100), (750, 1140)])
    arrow(d, [(750, 1340), (750, 1380)])
    arrow(d, [(750, 1520), (750, 1560)])

    # Side callout for a successful unlock.
    callout = (24, 1150, 330, 1340)
    arrow(d, [(350, 1235), (330, 1235)], color=ORANGE_LINE, width=4)
    panel(d, callout, ORANGE, ORANGE_LINE, radius=18)
    d.text((177, 1178), "开锁成功", font=CARD_TITLE_SMALL, fill=INK, anchor="mm")
    d.multiline_text(
        (177, 1214),
        "CH1 吸合 → 12V 锁缩回\nOLED 显示开锁来源\n5 秒自动回锁 → 锁舌弹出",
        font=font("msyh.ttc", 19),
        fill=INK,
        anchor="ma",
        align="center",
        spacing=5,
    )

    # Main loop return path.
    arrow(
        d,
        [(750, 1700), (750, 1750), (1300, 1750), (1300, 800), (1050, 800)],
        color=ARROW,
        width=4,
    )
    label(d, (1140, 1725), "循环")

    flow_box(d, start, ["上电复位"], GREEN, GREEN_LINE)
    flow_box(
        d,
        init,
        [
            "硬件初始化",
            "SysTick 1ms · USART1/2/3 · OLED · 键盘",
            "RC522 · AS608 · BLE 模块 · 继电器 CH1",
        ],
        BLUE,
        BLUE_LINE,
    )
    flow_box(
        d,
        app_init,
        [
            "App_Init",
            "从 Flash 读取配置 · 进入 LOCKED",
            "继电器释放 · 12V 电磁锁断电",
        ],
        BLUE,
        BLUE_LINE,
    )
    flow_box(d, loop, ["while (1)", "App_Loop();"], BLUE, BLUE_LINE)
    flow_box(
        d,
        poll,
        [
            "事件轮询",
            "10ms 键盘 · 100ms RC522",
            "150ms AS608 · 持续解析 BLE 行命令",
        ],
        BLUE,
        BLUE_LINE,
    )
    flow_box(
        d,
        state,
        [
            "状态机处理",
            "密码/虚位密码 · 管理员菜单 · 门卡/指纹",
            "蓝牙命令 · 自动回锁 · 错误锁定",
        ],
        GREEN,
        GREEN_LINE,
    )
    flow_box(
        d,
        display,
        [
            "OLED 刷新",
            "锁定 30 秒无操作 → 熄屏",
        ],
        ORANGE,
        ORANGE_LINE,
    )
    flow_box(
        d,
        idle,
        [
            "空闲等待",
            "屏幕熄灭时执行 WFI，SysTick 1ms 唤醒",
        ],
        ORANGE,
        ORANGE_LINE,
    )

    d.text(
        (750, 1845),
        "四种开锁来源：密码 / 指纹 / 门卡 / 蓝牙；蓝牙管理员会话：AUTH 后可远程管理密码、门卡和指纹。",
        font=FOOTER,
        fill=MUTED,
        anchor="mm",
    )

    img.save(OUT_DIR / "software_flow.png", dpi=(200, 200))


# 图3：1600x1050 门锁接线图（原有英文 docstring 说明低边开关的电流回路）。
def make_relay_wiring():
    """Generate the 12 V solenoid lock diagram using low-side switching.

    CH1 sits in the negative return path: battery + feeds the lock + directly,
    while battery - -> COM and NO -> lock - switch the negative side.
    """
    img = Image.new("RGB", (1600, 1050), BG)
    d = ImageDraw.Draw(img)
    d.text((800, 48), "12V 电磁锁执行回路接线图", font=TITLE, fill=INK, anchor="mm")
    d.text(
        (800, 102),
        "低边开关（继电器切断负极）：电池 + 与门锁 + 红线直连；电池 − → COM；NO → 门锁 −",
        font=SUBTITLE,
        fill=MUTED,
        anchor="mm",
    )

    battery = (70, 260, 430, 500)
    relay = (570, 180, 1050, 470)
    lock = (1170, 260, 1530, 500)
    card(
        d,
        battery,
        "12V 锂电池组",
        ["12V / 2800mAh", "3 节锂电 · XH2.54 接口", "仅作门锁回路电源"],
        BLUE,
        BLUE_LINE,
    )
    card(
        d,
        relay,
        "3 路继电器模块 · CH1",
        ["线圈 VCC=5V，GND → 逻辑地", "IN1 ← PB13，高电平吸合", "螺丝端子：COM / NO / NC"],
        ORANGE,
        ORANGE_LINE,
        body_font=font("msyh.ttc", 20),
    )
    card(
        d,
        lock,
        "LY03C 电磁锁",
        ["DC12V · 0.4A", "通电缩回 / 断电弹出", "行程 10mm"],
        PURPLE,
        PURPLE_LINE,
    )

    # Terminal dots on the bottom edge of the relay board. Labels sit inside the box.
    terminals = {"COM": 690, "NO": 810, "NC": 930}
    terminal_y = 470
    for name, x in terminals.items():
        d.ellipse((x - 12, terminal_y - 12, x + 12, terminal_y + 12), fill=WHITE, outline=INK, width=3)
        d.text((x, terminal_y - 38), name, font=ARROW_FONT, fill=INK if name != "NC" else MUTED, anchor="mm")
    d.text((930, terminal_y + 25), "不接", font=ARROW_FONT, fill=MUTED, anchor="mm")

    # Battery and lock terminals on the side facing the relay board.
    d.text((408, 340), "+", font=font("msyhbd.ttc", 28), fill=(185, 45, 45), anchor="rm")
    d.text((408, 440), "−", font=font("msyhbd.ttc", 28), fill=INK, anchor="rm")
    d.text((1192, 340), "+", font=font("msyhbd.ttc", 28), fill=(185, 45, 45), anchor="lm")
    d.text((1192, 440), "−", font=font("msyhbd.ttc", 28), fill=INK, anchor="lm")

    red = (190, 45, 45)
    black = (45, 52, 60)
    # ① Battery + -> lock +: the positive rail is wired straight through (red).
    arrow(d, [(430, 340), (475, 340), (475, 145), (1125, 145), (1125, 340), (1170, 340)], color=red, width=5)
    label(d, (800, 145), "红线直连（正极不经过继电器）")
    # ② Battery - -> COM: the low-side contact switches the negative return (black).
    arrow(d, [(430, 440), (510, 440), (510, 590), (690, 590), (690, 482)], color=black, width=5)
    # ③ NO -> lock -: negative side of the solenoid coil (black).
    arrow(d, [(810, 482), (810, 530), (1090, 530), (1090, 440), (1170, 440)], color=black, width=5)

    # Compact legend below the schematic.
    d.rounded_rectangle((70, 760, 1530, 875), radius=14, fill=WHITE, outline=(205, 215, 225), width=2)
    d.text((100, 793), "①", font=font("msyhbd.ttc", 28), fill=red, anchor="lm")
    d.text((145, 793), "电池 + ↔ 门锁 +（红线直连）", font=font("msyhbd.ttc", 24), fill=INK, anchor="lm")
    d.text((590, 793), "②", font=font("msyhbd.ttc", 28), fill=black, anchor="lm")
    d.text((635, 793), "电池 − → CH1 COM", font=font("msyhbd.ttc", 24), fill=INK, anchor="lm")
    d.text((1010, 793), "③", font=font("msyhbd.ttc", 28), fill=black, anchor="lm")
    d.text((1055, 793), "CH1 NO → 门锁 −", font=font("msyhbd.ttc", 24), fill=INK, anchor="lm")
    d.text((100, 840), "低边开关：正极红线直连，负极黑线经 COM–NO 通断；线色以实物为准，端子以丝印为准，杜邦线拧紧。", font=ARROW_FONT, fill=MUTED, anchor="lm")

    d.text(
        (800, 917),
        "PB13=1 → CH1 线圈吸合 → COM–NO 闭合、负极回路接通 → 12V 加在锁两端 → 锁舌缩回（开锁）",
        font=font("msyh.ttc", 23),
        fill=INK,
        anchor="mm",
    )
    d.text(
        (800, 958),
        "PB13=0 或 5 秒自动回锁 → 继电器释放 → COM–NO 断开、负极回路切断 → 门锁断电 → 弹簧使锁舌弹出（上锁）",
        font=font("msyh.ttc", 23),
        fill=INK,
        anchor="mm",
    )
    d.text(
        (800, 1010),
        "注意：低边开关切断的是门锁负极回路；12V 回路与 USB 5V / 3.3V 逻辑供电仍相互独立，锂电池负极不要接 STM32 或 ST-Link 的 GND。",
        font=font("msyhbd.ttc", 21),
        fill=(185, 45, 45),
        anchor="mm",
    )
    img.save(OUT_DIR / "relay_wiring.png", dpi=(200, 200))


# 命令行入口：确保输出目录存在，依次重绘三张图片并覆盖同名 PNG；不修改其他文档。
def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    make_system_block()
    make_software_flow()
    make_relay_wiring()


if __name__ == "__main__":
    main()
