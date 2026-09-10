#!/usr/bin/env python3
"""Control the ailink USB bridge GPIO / PWM bank from the host.

Talks vendor requests 0x60-0x62 (GPIO) and 0x65-0x66 (PWM) on EP0 of the
composite device (1209:0010, product string "ailink USB bridge"). Control
transfers do not claim any interface, so this tool coexists with cdc_acm
and open ttyACM ports.

Bank bit -> pin mapping (see applications/usb_bridge/bridge_gpio.c):
  bit 0..7 = PB0, PB1, PB2, PB8, PB9, PB10, PA1, PA8

All eight pins can be hardware PWM (independent duty; some share frequency):
  PB0/PB1 = TIM3, PB2/PB10 = TIM2, PB8 = TIM10, PB9 = TIM11,
  PA1 = TIM5, PA8 = TIM1

Usage:
  ailink-gpio.py dir <mask> <dir>      configure: bit=1 in <dir> -> output
  ailink-gpio.py set <mask> <value>    drive output pins
  ailink-gpio.py get                   read all pin levels / PWM state
  ailink-gpio.py pulse <mask> --ms N   drive high then low for N ms
  ailink-gpio.py pwm <pin> --hz F --duty D
  ailink-gpio.py pwm <pin> --period-us P --pulse-us W
  ailink-gpio.py pwm <pin> --off
  ailink-gpio.py pwm <pin>             query one pin

<pin> is a bank bit 0..7 or a name (PB0, PA8, ...).
Masks/values accept decimal (255), hex (0xFF) or binary (0b11110000).
Examples:
  ailink-gpio.py dir 0xFF 0xFF
  ailink-gpio.py set 0x0F 0x05
  ailink-gpio.py pwm PA8 --hz 1000 --duty 25
  ailink-gpio.py pwm 3 --period-us 20000 --pulse-us 1500
  ailink-gpio.py pwm PB0 --off
"""

import argparse
import struct
import sys
import time

import usb.core
import usb.util

VID = 0x1209
PID = 0x0010
PRODUCT = "ailink USB bridge"

REQ_CONFIG = 0x60
REQ_WRITE = 0x61
REQ_READ = 0x62
REQ_PWM_SET = 0x65
REQ_PWM_GET = 0x66

PIN_NAMES = ["PB0", "PB1", "PB2", "PB8", "PB9", "PB10", "PA1", "PA8"]
PWM_TIMERS = [
    "TIM3_CH3", "TIM3_CH4", "TIM2_CH4", "TIM10_CH1",
    "TIM11_CH1", "TIM2_CH3", "TIM5_CH2", "TIM1_CH1",
]

REQTYPE_OUT = usb.util.build_request_type(
    usb.util.CTRL_OUT, usb.util.CTRL_TYPE_VENDOR, usb.util.CTRL_RECIPIENT_DEVICE)
REQTYPE_IN = usb.util.build_request_type(
    usb.util.CTRL_IN, usb.util.CTRL_TYPE_VENDOR, usb.util.CTRL_RECIPIENT_DEVICE)


def find_device():
    for dev in usb.core.find(idVendor=VID, idProduct=PID, find_all=True):
        try:
            if usb.util.get_string(dev, dev.iProduct) == PRODUCT:
                return dev
        except usb.core.USBError:
            continue  # real FT2232H without permission etc.
    sys.exit(f"no {PRODUCT} ({VID:04x}:{PID:04x}) found "
             "(check cable / udev permissions)")


def parse_byte(text: str) -> int:
    value = int(text, 0)
    if not 0 <= value <= 0xFF:
        raise argparse.ArgumentTypeError(f"{text}: out of 0..255")
    return value


def parse_pin(text: str) -> int:
    key = text.strip().lower()
    lookup = {name.lower(): i for i, name in enumerate(PIN_NAMES)}
    lookup.update({str(i): i for i in range(8)})
    if key not in lookup:
        raise argparse.ArgumentTypeError(
            f"{text}: expected 0..7 or one of {', '.join(PIN_NAMES)}")
    return lookup[key]


def pwm_get(dev, pin: int):
    data = dev.ctrl_transfer(REQTYPE_IN, REQ_PWM_GET, pin, 0, 12)
    period_ns, pulse_ns, flags = struct.unpack_from("<III", bytes(data))
    return period_ns, pulse_ns, bool(flags & 1)


def pwm_set(dev, pin: int, period_ns: int, pulse_ns: int) -> None:
    payload = struct.pack("<II", period_ns, pulse_ns)
    dev.ctrl_transfer(REQTYPE_OUT, REQ_PWM_SET, (1 << 8) | pin, 0, payload)


def pwm_off(dev, pin: int) -> None:
    dev.ctrl_transfer(REQTYPE_OUT, REQ_PWM_SET, (0 << 8) | pin, 0)


def format_pwm(period_ns: int, pulse_ns: int, enabled: bool) -> str:
    if not enabled or period_ns == 0:
        return "off"
    hz = 1e9 / period_ns
    duty = 100.0 * pulse_ns / period_ns
    return f"{hz:.3f} Hz  duty {duty:.2f}%  period {period_ns} ns  pulse {pulse_ns} ns"


def main() -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_dir = sub.add_parser("dir", help="configure pin directions")
    p_dir.add_argument("mask", type=parse_byte)
    p_dir.add_argument("dir", type=parse_byte)

    p_set = sub.add_parser("set", help="write output pins")
    p_set.add_argument("mask", type=parse_byte)
    p_set.add_argument("value", type=parse_byte)

    sub.add_parser("get", help="read pin levels and PWM state")

    p_pulse = sub.add_parser("pulse", help="pulse pins high for --ms")
    p_pulse.add_argument("mask", type=parse_byte)
    p_pulse.add_argument("--ms", type=int, default=100)

    p_pwm = sub.add_parser("pwm", help="configure or query hardware PWM")
    p_pwm.add_argument("pin", type=parse_pin)
    p_pwm.add_argument("--off", action="store_true", help="stop PWM, pin becomes input")
    p_pwm.add_argument("--hz", type=float, help="frequency in Hz")
    p_pwm.add_argument("--duty", type=float, help="duty cycle 0..100")
    p_pwm.add_argument("--period-us", type=float, dest="period_us")
    p_pwm.add_argument("--pulse-us", type=float, dest="pulse_us")
    p_pwm.add_argument("--period-ns", type=int, dest="period_ns")
    p_pwm.add_argument("--pulse-ns", type=int, dest="pulse_ns")

    args = ap.parse_args()
    dev = find_device()

    if args.cmd == "dir":
        dev.ctrl_transfer(REQTYPE_OUT, REQ_CONFIG, (args.dir << 8) | args.mask, 0)
    elif args.cmd == "set":
        dev.ctrl_transfer(REQTYPE_OUT, REQ_WRITE, (args.value << 8) | args.mask, 0)
    elif args.cmd == "get":
        data = dev.ctrl_transfer(REQTYPE_IN, REQ_READ, 0, 0, 3)
        levels, dirs = data[0], data[1]
        pwms = data[2] if len(data) >= 3 else 0
        print(f"levels: 0x{levels:02X} 0b{levels:08b}")
        print(f"dirs  : 0x{dirs:02X} 0b{dirs:08b} (1=output)")
        print(f"pwm   : 0x{pwms:02X} 0b{pwms:08b} (1=pwm)")
        for i in range(8):
            if pwms >> i & 1:
                period_ns, pulse_ns, enabled = pwm_get(dev, i)
                print(f"  bit{i} {PIN_NAMES[i]:>4} {PWM_TIMERS[i]:>8}: pwm  "
                      f"{format_pwm(period_ns, pulse_ns, enabled)}")
            else:
                print(f"  bit{i} {PIN_NAMES[i]:>4} {PWM_TIMERS[i]:>8}: "
                      f"{'out' if dirs >> i & 1 else 'in '} "
                      f"{'H' if levels >> i & 1 else 'L'}")
    elif args.cmd == "pulse":
        dev.ctrl_transfer(REQTYPE_OUT, REQ_CONFIG, (args.mask << 8) | args.mask, 0)
        dev.ctrl_transfer(REQTYPE_OUT, REQ_WRITE, (args.mask << 8) | args.mask, 0)
        time.sleep(args.ms / 1000)
        dev.ctrl_transfer(REQTYPE_OUT, REQ_WRITE, (0 << 8) | args.mask, 0)
    elif args.cmd == "pwm":
        pin = args.pin
        if args.off:
            pwm_off(dev, pin)
            return 0
        want_set = any(v is not None for v in (
            args.hz, args.duty, args.period_us, args.pulse_us,
            args.period_ns, args.pulse_ns))
        if not want_set:
            period_ns, pulse_ns, enabled = pwm_get(dev, pin)
            print(f"bit{pin} {PIN_NAMES[pin]} {PWM_TIMERS[pin]}: "
                  f"{format_pwm(period_ns, pulse_ns, enabled)}")
            return 0
        if args.period_ns is not None or args.pulse_ns is not None:
            if args.period_ns is None or args.pulse_ns is None:
                sys.exit("--period-ns and --pulse-ns must be used together")
            period_ns, pulse_ns = args.period_ns, args.pulse_ns
        elif args.period_us is not None or args.pulse_us is not None:
            if args.period_us is None or args.pulse_us is None:
                sys.exit("--period-us and --pulse-us must be used together")
            period_ns = int(round(args.period_us * 1000.0))
            pulse_ns = int(round(args.pulse_us * 1000.0))
        elif args.hz is not None or args.duty is not None:
            if args.hz is None or args.duty is None:
                sys.exit("--hz and --duty must be used together")
            if args.hz <= 0 or not 0 <= args.duty <= 100:
                sys.exit("frequency must be > 0 and duty in 0..100")
            period_ns = int(round(1e9 / args.hz))
            pulse_ns = int(round(period_ns * args.duty / 100.0))
        else:
            sys.exit("specify --hz/--duty, --period-us/--pulse-us, or --period-ns/--pulse-ns")
        if period_ns < 1000 or period_ns > 1_000_000_000:
            sys.exit("period must be 1 us .. 1 s")
        if pulse_ns > period_ns:
            sys.exit("pulse cannot exceed period")
        pwm_set(dev, pin, period_ns, pulse_ns)
    return 0


if __name__ == "__main__":
    sys.exit(main())
