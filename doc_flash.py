import serial, time

ser = serial.Serial('COM3', 921600, timeout=5)
time.sleep(2)
ser.reset_input_buffer()

print("Dang doc 4MB tu chip 25QH32...")
ser.write(b'R')

data = bytearray()
while len(data) < 4194304:
    chunk = ser.read(4194304 - len(data))
    if not chunk:
        print("Loi timeout tai byte:", len(data))
        break
    data.extend(chunk)
    print(f"\rTien do: {len(data) * 100 // 4194304}% ({len(data)}/4194304 bytes)", end="")

with open("dump1.bin", "wb") as f:
    f.write(data)
print("\nXong! Da luu dump1.bin")
ser.close()
