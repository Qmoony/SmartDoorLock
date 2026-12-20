from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

OUT_DIR = Path(__file__).resolve().parent
FONT_DIR = Path(r"C:\Windows\Fonts")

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


def make_system_block():
    img = Image.new("RGB", (1600, 1040), BG)
    d = ImageDraw.Draw(img)

    d.text((800, 46), "SmartDoorLock 系统硬件连接框图", font=TITLE, fill=INK, anchor="mm")
    d.text(
        (800, 102),
        "最小硬件方案：无电磁锁、无专用电源；继电器 CH1 作为开锁执行输出",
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
        ["控制: PB13", "VCC=5V，高电平吸合", "不接电磁锁 / 12V"],
        ORANGE,
        ORANGE_LINE,
    )
    card(
        d,
        hc06_box,
        "HC-06 蓝牙",
        ["USART3: PB10=TX, PB11=RX", "9600 bps，VCC=5V", "经典蓝牙 SPP"],
        GREEN,
        GREEN_LINE,
    )

    panel(d, center_box, NAVY, NAVY, radius=26)
    cx = 800
    d.text((cx, 412), "STM32F103C8T6", font=CENTER_TITLE, fill=WHITE, anchor="mm")
    d.line((635, 445, 965, 445), fill=(155, 178, 205), width=2)
    d.multiline_text(
        (cx, 470),
        "ARM Cortex-M3 @ 72MHz\n64KB Flash / 20KB RAM\n裸机前后台，无 RTOS\n继电器 CH1 = 开锁执行输出",
        font=CENTER_BODY,
        fill=WHITE,
        anchor="ma",
        align="center",
        spacing=8,
    )

    d.text(
        (800, 986),
        "供电：OLED / RC522 / AS608 = 3.3V；HC-06 / 继电器 VCC = 5V；全部共地。",
        font=FOOTER,
        fill=MUTED,
        anchor="mm",
    )
    d.text(
        (800, 1018),
        "调试串口：USART1 PA9/PA10，115200；下载调试：SWD PA13/PA14。",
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
    callout = (40, 1150, 300, 1320)
    arrow(d, [(350, 1235), (300, 1235)], color=ORANGE_LINE, width=4)
    panel(d, callout, ORANGE, ORANGE_LINE, radius=18)
    d.text((170, 1180), "开锁成功", font=CARD_TITLE_SMALL, fill=INK, anchor="mm")
    d.multiline_text(
        (170, 1218),
        "CH1 继电器吸合\nOLED 显示开锁来源\n5 秒自动回锁",
        font=CARD_BODY_SMALL,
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
            "RC522 · AS608 · HC-06 · Relay",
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
            "继电器断开 · 显示启动画面",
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
            "150ms AS608 · 持续解析 HC-06 行命令",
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
        "四种开锁来源：密码 / 指纹 / 门卡 / 蓝牙；蓝牙命令：OPEN / LOCK / STATUS。",
        font=FOOTER,
        fill=MUTED,
        anchor="mm",
    )

    img.save(OUT_DIR / "software_flow.png", dpi=(200, 200))


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    make_system_block()
    make_software_flow()


if __name__ == "__main__":
    main()
