// Web Bluetooth 헬퍼 — 초기설정에서 폰↔ESP 직접 연결.
// 펌웨어 main.cpp 의 UUID/프로토콜과 1:1.
//   CMD 특성: [0x01 bld rH rL]=SET_ROOM, [0x02 epoch4B]=SET_TIME, [0x03]=TEST_RENDER
//   SCHED 특성: BEGIN[0x01 lenH lenL] → DATA[0x02 ...] → 결과 노티(0x00 ok)
// Android Chrome + HTTPS(보안 컨텍스트) 필요.

const SVC_UUID   = 'e9a40001-3c5b-4e6a-9f2d-1a7b8c0d2e4f'
const INFO_UUID  = 'e9a40002-3c5b-4e6a-9f2d-1a7b8c0d2e4f'
const CMD_UUID   = 'e9a40003-3c5b-4e6a-9f2d-1a7b8c0d2e4f'
const SCHED_UUID = 'e9a40004-3c5b-4e6a-9f2d-1a7b8c0d2e4f'

const CHUNK = 180   // BLE write 청크(MTU 247 대비 여유)

let device = null
let cmdChar = null
let schedChar = null
let infoChar = null
let _onDisconnect = null

// 끊김 구독: UI가 connected 상태를 동기화할 수 있게 한다.
export function onDisconnect(cb) { _onDisconnect = cb }

function handleDisconnect() {
  cmdChar = null
  schedChar = null
  infoChar = null
  if (_onDisconnect) _onDisconnect()
}

export const bleSupported = () =>
  typeof navigator !== 'undefined' && !!navigator.bluetooth

export function isConnected() {
  return !!(device && device.gatt && device.gatt.connected)
}

export async function connect() {
  device = await navigator.bluetooth.requestDevice({
    filters: [{ namePrefix: 'ePaper-' }],
    optionalServices: [SVC_UUID],
  })
  device.removeEventListener('gattserverdisconnected', handleDisconnect)
  device.addEventListener('gattserverdisconnected', handleDisconnect)
  const server = await device.gatt.connect()
  const svc = await server.getPrimaryService(SVC_UUID)
  cmdChar = await svc.getCharacteristic(CMD_UUID)
  schedChar = await svc.getCharacteristic(SCHED_UUID)
  try { infoChar = await svc.getCharacteristic(INFO_UUID) } catch { infoChar = null }
  return device.name || '(이름 없음)'
}

// ESP의 기존 정체성을 INFO 특성(7B: configured,building,rH,rL,unit,fw,err)에서 읽는다.
// 이름 변경 시 옛 id(=호수)를 서버에서 지우고, 유닛을 프리필하기 위함. 미설정/실패면 id=null.
export async function readIdentity() {
  if (!infoChar) return { configured: false, id: null, unit: 1 }
  try {
    const v = await infoChar.readValue()
    const configured = v.getUint8(0) === 1
    const building = String.fromCharCode(v.getUint8(1))
    const room = (v.getUint8(2) << 8) | v.getUint8(3)
    const unit = v.byteLength > 4 ? (v.getUint8(4) || 1) : 1
    return { configured, building, room, unit, id: configured ? `${building}${room}` : null }
  } catch { return { configured: false, id: null, unit: 1 } }
}

export function disconnect() {
  if (device && device.gatt && device.gatt.connected) device.gatt.disconnect()
}

function ensure() {
  if (!cmdChar || !schedChar) throw new Error('먼저 BLE 연결을 하세요.')
}

export async function setRoom(building, room, unit = 1) {
  ensure()
  const b = building.charCodeAt(0)
  await cmdChar.writeValueWithResponse(
    new Uint8Array([0x01, b, (room >> 8) & 0xff, room & 0xff, unit & 0xff]))
}

export async function setTime(epoch = Math.floor(Date.now() / 1000)) {
  ensure()
  await cmdChar.writeValueWithResponse(
    new Uint8Array([0x02, (epoch >>> 24) & 0xff, (epoch >>> 16) & 0xff,
                    (epoch >>> 8) & 0xff, epoch & 0xff]))
  return epoch
}

export async function testRender() {
  ensure()
  await cmdChar.writeValueWithResponse(new Uint8Array([0x03]))
}

// schedule.json(문자열) → BEGIN + DATA 청크 업로드. 결과 노티 0x00 대기.
export async function uploadSchedule(jsonStr) {
  ensure()
  const data = new TextEncoder().encode(jsonStr)
  const result = new Promise((resolve, reject) => {
    const onNotify = (e) => {
      const code = e.target.value.getUint8(0)
      if (code === 0x04) return                 // begin-ack, 계속
      schedChar.removeEventListener('characteristicvaluechanged', onNotify)
      schedChar.stopNotifications().catch(() => {})
      code === 0x00 ? resolve()
        : reject(new Error(`업로드 실패 코드 0x${code.toString(16).padStart(2, '0')}`))
    }
    schedChar.addEventListener('characteristicvaluechanged', onNotify)
    setTimeout(() => {
      schedChar.removeEventListener('characteristicvaluechanged', onNotify)
      reject(new Error('업로드 응답 타임아웃'))
    }, 15000)
  })
  // BEGIN
  await schedChar.startNotifications()
  await schedChar.writeValueWithResponse(
    new Uint8Array([0x01, (data.length >> 8) & 0xff, data.length & 0xff]))
  // DATA
  for (let i = 0; i < data.length; i += CHUNK) {
    const part = data.slice(i, i + CHUNK)
    const frame = new Uint8Array(part.length + 1)
    frame[0] = 0x02
    frame.set(part, 1)
    await schedChar.writeValueWithResponse(frame)
  }
  return result
}
