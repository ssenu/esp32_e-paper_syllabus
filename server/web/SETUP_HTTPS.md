# 초기설정(Web Bluetooth)용 HTTPS 실행

초기설정 페이지(`/#/setup`)는 폰의 **Web Bluetooth**로 ESP에 직접 연결한다.
Web Bluetooth는 **보안 컨텍스트(HTTPS 또는 localhost)** 에서만 동작하므로,
폰(Android Chrome)에서 쓰려면 서버를 **HTTPS**로 띄워야 한다. (iOS는 Web Bluetooth 미지원)

## 방법 A — mkcert (경고 없는 깔끔한 인증서, 권장)

```powershell
# 1) mkcert 설치(choco install mkcert) 후 로컬 CA 등록
mkcert -install
# 2) 서버 PC의 LAN IP로 인증서 발급 (ipconfig 로 IP 확인, 예: 192.168.0.10)
mkcert 192.168.0.10
#  → 192.168.0.10.pem (cert) / 192.168.0.10-key.pem (key) 생성
# 3) HTTPS 로 실행
uv run --with fastapi --with "uvicorn[standard]" --with pyserial uvicorn web.app:app `
  --host 0.0.0.0 --port 8443 `
  --ssl-certfile 192.168.0.10.pem --ssl-keyfile 192.168.0.10-key.pem
```

폰에서 `https://192.168.0.10:8443/#/setup` 접속.
- 경고 없이 쓰려면 폰에도 mkcert 루트 CA를 설치(`mkcert -CAROOT`의 rootCA.pem을 폰에 전송→신뢰).
- CA 미설치면 최초 접속 시 인증서 경고가 뜨는데 "계속 진행"하면 보안 컨텍스트로 동작한다.

## 방법 B — 자체서명(openssl, 경고 수락)

```powershell
openssl req -x509 -newkey rsa:2048 -nodes -keyout key.pem -out cert.pem -days 365 `
  -subj "/CN=192.168.0.10" -addext "subjectAltName=IP:192.168.0.10"
uv run --with fastapi --with "uvicorn[standard]" --with pyserial uvicorn web.app:app `
  --host 0.0.0.0 --port 8443 --ssl-certfile cert.pem --ssl-keyfile key.pem
```
폰에서 접속 시 경고 → "계속 진행"(자체서명이라 신뢰 경고는 정상). 진행하면 Web Bluetooth 동작.

## 주의
- 폰과 서버 PC가 **같은 WiFi(LAN)** 에 있어야 한다.
- 메인페이지(시간표·예약)는 HTTP로도 되지만, 초기설정 BLE는 HTTPS 필수.
- LoRa 전송/시간동기를 함께 쓰려면 COM4가 다른 프로세스에 점유되지 않아야 한다.
