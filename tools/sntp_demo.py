"""最小 SNTP 客户端，用来看清"到底发了什么数据"。
只做演示：手搓 48 字节 UDP 包发给 ntp.aliyun.com，解析回来算什么。
运行： python tools/sntp_demo.py
"""
import socket
import struct
import time

SERVER = "ntp.aliyun.com"
NTP_EPOCH_DELTA = 2208988800  # 1900-01-01 到 1970-01-01 的秒数


def to_ntp_ts(ts: float) -> bytes:
    sec = ts + NTP_EPOCH_DELTA
    whole = int(sec)
    frac = int((sec - whole) * (1 << 32))
    return struct.pack("!II", whole, frac)


def from_ntp_ts(raw: bytes) -> float:
    whole, frac = struct.unpack("!II", raw)
    return (whole - NTP_EPOCH_DELTA) + frac / (1 << 32)


# ① 组一个 48 字节请求：LI=0, VN=4, Mode=3(client) -> 首字节 0x23
packet = bytearray(48)
packet[0] = (0 << 6) | (4 << 3) | 3
t1 = time.time()
packet[40:48] = to_ntp_ts(t1)          # Transmit Timestamp = "我发出的时刻"

print("发出的 48 字节（十六进制）：")
for i in range(0, 48, 8):
    print("  %02d: %s" % (i, " ".join("%02x" % b for b in packet[i:i + 8])))
print("首字节 0x%02x = LI(0)|VN(4)|Mode(3=client)" % packet[0])
print("只有最后 8 字节非零：那是设备发出的时刻（Transmit Timestamp）\n")

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)   # UDP
sock.settimeout(3)
sock.sendto(bytes(packet), (SERVER, 123))
data, addr = sock.recvfrom(1024)
t4 = time.time()

print("收到 %d 字节，来自 %s:%d" % (len(data), addr[0], addr[1]))
print("首字节 0x%02x = Mode(%d=server)" % (data[0], data[0] & 0x07))

t2 = from_ntp_ts(data[32:40])   # Receive Timestamp：服务器收到请求的时刻
t3 = from_ntp_ts(data[40:48])   # Transmit Timestamp：服务器发出响应的时刻
orig = from_ntp_ts(data[24:32]) # Origin Timestamp：服务器把我们发的时间原样回显

print("\n四个时间戳（这是 NTP 的核心）：")
print("  t1 设备发出     = %.6f" % t1)
print("  t2 服务器收到   = %.6f" % t2)
print("  t3 服务器发出   = %.6f" % t3)
print("  t4 设备收到     = %.6f" % t4)
print("  Origin 回显     = %.6f  (应等于 t1)" % orig)

delay = (t4 - t1) - (t3 - t2)
offset = ((t2 - t1) + (t3 - t4)) / 2
print("\n计算结果：")
print("  往返延迟 delay = %.6f 秒" % delay)
print("  本机偏差 offset = %+.6f 秒  (负数=本机慢)" % offset)
print("  校准后的现在   = %.6f" % (time.time() + offset))
