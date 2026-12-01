import numpy as np
import matplotlib.pyplot as plt

name = "build/rxdata_bpsk.pcm"

data = []
imag = []
real = []
counter = 0
count = []
rx_int = []
r = 0
im = 0

with open(name, "rb") as f:
    index = 0
    while (byte := f.read(2)):
        if(index % 2 == 0):
            real.append(int.from_bytes(byte, byteorder='little', signed=True))
            r = int.from_bytes(byte, byteorder='little', signed=True)
            counter += 1
            count.append(counter)
        else:
            imag.append(int.from_bytes(byte, byteorder='little', signed=True))
            im = int.from_bytes(byte, byteorder='little', signed=True)
        index += 1

iq = np.array(real, dtype=float) + 1j * np.array(imag, dtype=float)

fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(10, 10))

ax1.plot(count, imag, color='red', label='Imag (Q)', alpha=0.7)  
ax1.plot(count, real, color='blue', label='Real (I)', alpha=0.7) 
ax1.plot(count, np.abs(iq), color='green', label='Magnitude', alpha=0.7)
ax1.set_title("IQ Signals over Time")
ax1.set_xlabel("Sample Index")
ax1.set_ylabel("Amplitude")
ax1.legend()
ax1.grid(True)

ax2.scatter(real, imag, s=2, color='purple', alpha=0.5)
ax2.set_title("Constellation Diagram")
ax2.set_xlabel("In-Phase (I)")
ax2.set_ylabel("Quadrature-Phase (Q)")
ax2.axhline(0, color='black', linewidth=0.8, linestyle='--')
ax2.axvline(0, color='black', linewidth=0.8, linestyle='--')
ax2.grid(True)
ax2.axis('equal')

plt.tight_layout()
plt.show()