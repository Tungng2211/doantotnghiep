# UART Command Reference

## Tong quan
File nay mo ta cac lenh UART theo tung nhom chuc nang hien co trong firmware.

Baudrate Serial: 115200

## Nhom he thong
- HELP
  - Hien danh sach lenh
- SHOW
- GET
  - Hien cau hinh VietQR hien tai

## Nhom cau hinh VietQR
- SET BANK <6-digit-bin>
  - Vi du: SET BANK 970423
- SET STK <account-no>
  - Vi du: SET STK 0982583212
- SET NAME <receiver-name>
  - Vi du: SET NAME CONG TY ABC
- SET CITY <city>
  - Vi du: SET CITY HANOI
- SET NOTE <transfer-content>
  - Vi du: SET NOTE DONHANG001

Ghi chu:
- Cac gia tri tren duoc luu vao NVS, reboot van giu.

## Nhom QR thanh toan
- QR <amount>
  - Vi du: QR 150000
- <amount>
  - Vi du: 150000

Ket qua:
- Tao payload VietQR
- Hien QR len TFT

## Nhom LED RGB (WS2812 IO42)
- LEDTEST
  - Chay test RED -> GREEN -> YELLOW
- LED RED
- LED GREEN
- LED YELLOW
- LED OFF

## Nhom input event (khong can lenh)
Ba input duoc theo doi su kien tu dong:
- BARIE_MO_LOADCELL
- TIEM_CAN_TREN_CAU
- NUT_THU_CONG

Khi doi trang thai, firmware in log (chi khi RUNTIME_VERBOSE_LOG = true):
- INPUT <TEN_INPUT> -> ACTIVE
- INPUT <TEN_INPUT> -> IDLE

Ghi chu:
- Mac dinh firmware ban production TAT log nay de tranh spam Serial.
- De bat log verbose, sua dong: static const bool RUNTIME_VERBOSE_LOG = false; -> true trong main.cpp.

## Nhom servo gate
Hien tai KHONG mo lenh UART cho servo theo yeu cau.

Servo van duoc khoi tao san:
- Pin: IO2
- Dong: 0 do
- Mo: 90 do

Cac ham noi bo da san sang de goi trong logic:
- servoOpen()
- servoClose()
- setServoAngle(angle)

## Nhom loadcell HX711
Da mo command calibration qua UART de khong can sua code lai.

Chan dung:
- DAT: IO4
- SCK: IO5

Firmware co log:
- LOADCELL: ready on DAT=IO4 SCK=IO5
- LOADCELL: HX711 not ready (neu loi ket noi)

Ghi chu:
- Firmware khong spam log dao dong LOADCELL lien tuc tren Serial.
- Lenh UART (vi du: LC CALIB) hoat dong duoc ngay ca khi dang o man hinh startup
  (ping ket noi tram A-B hoac chon huong khoi dong).

Lenh UART cho loadcell:
- LC SHOW
  - Xem trang thai ready, chan, scale hien tai
- LC REINIT
  - Khoi dong lai HX711 (dung khi cam day sau khi da bat nguon, hoac sau loi ket noi)
- LC TARE
  - Dua can ve moc 0 khi dang khong tai, luu offset vao NVS
- LC ZERO
  - Alias cua LC TARE
- LC RAW
  - Doc gia tri ADC raw
- LC READ [samples]
  - Doc gia tri units, vi du: LC READ 10
- LC OFFSET <raw_offset>
  - Dat offset thu cong va luu NVS
- LC SCALE <factor>
  - Dat he so scale thu cong va luu NVS, vi du: LC SCALE 1234.56
- LC CAL <known_weight>
  - Calibrate theo vat mau da biet trong luong
  - Vi du: LC CAL 500 (neu dang dat qua 500g)
  - Phu hop khi da tare truoc va can set nhanh
- LC CALIB
  - Wizard calibrate day du:
    1) Bo tai, nhan Enter
    2) He thong tare 20 mau -> OFFSET
    3) Dat vat mau, nhap so gram nguyen -> Enter
    4) He thong tinh SCALE va luu ca OFFSET + SCALE vao NVS

Luu y theo tung tram:
- NVS la cuc bo tren moi ESP32, nen tram A/B can chay LC CALIB rieng.

Quy trinh goi y calibration nhanh:
1. Bo het tai tren can
2. Go LC CALIB
3. Nhan Enter de xac nhan moc 0
4. Dat vat mau (vi du 500g), nhap 500 + Enter
5. Kiem tra lai bang LC READ 10

## Vi du chuoi thao tac
1. SHOW
2. SET BANK 970423
3. SET STK 0982583212
4. SET NOTE DONHANG001
5. LC CALIB
6. LC READ 10
7. QR 10000
8. LEDTEST