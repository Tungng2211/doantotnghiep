# Gate IoT VietQR (ESP32-S3 + TFT)

## Muc tieu
Build tung chuc nang theo tung buoc cho he thong gate iot, uu tien test nhanh bang Serial va TFT.

## Trang thai hien tai
- VietQR offline (khong can WiFi) tren TFT ST7789 240x320.
- Cau hinh VietQR qua UART va luu NVS:
  - Bank BIN
  - So tai khoan
  - Ten nguoi nhan
  - Thanh pho
  - Noi dung chuyen khoan (NOTE)
- Input event theo AceButton:
  - BARIE_MO_LOADCELL
  - TIEM_CAN_TREN_CAU
  - NUT_THU_CONG
  - Serial chi in khi input do doi trang thai.
- LED RGB 1 day (WS2812 style) tren IO42.
- Servo gate tren IO2 (ham noi bo de goi trong logic, hien tai khong dieu khien bang UART).
- Loadcell HX711:
  - DAT IO4
  - SCK IO5

## Tai lieu UART rieng
Danh sach lenh UART da tach rieng theo tung chuc nang trong file:

README_UART.md

## Tai lieu thiet ke dieu phoi 2 tram
Phan tich bai toan dieu pho ixe qua cau (FIFO, gioi han tai trong, UART 2 tram, state machine):

README_BRIDGE_CONTROL.md

## Mo phong Python
Da co app mo phong 2 tram bang Tkinter de test thuat toan truoc khi hoan thien phan cung:

bridge_simulator.py

Chuc nang mo phong:
- 2 tram A/B chay dong thoi.
- Cua so N giay (default 30s).
- Gioi han tai trong cau.
- FIFO queue tung tram.
- Trigger sensor tung tram thu cong.
- Den giao thong xanh/do/vang theo state.
- Log su kien ENTER/EXIT/chuyen huong.

## Ghi chu
- NOTE duoc dua vao field 62-08 cua payload VietQR.
- So LED dang dung trong code la RGB_LED_COUNT = 7.
- He so loadcell hien tai la gia tri tam thoi, can calibration khi co vat mau.

## Ke hoach tiep theo
1. Them bo lenh calibration loadcell qua UART (tare, set scale, calib theo vat mau).
2. Them state machine dong/mo barie theo input + loadcell.
3. Hoan thien luong thanh toan va trigger mo cong an toan.
