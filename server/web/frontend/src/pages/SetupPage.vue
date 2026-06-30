<script setup>
import { ref, computed } from 'vue'
import { api } from '../api'
import * as ble from '../ble'

const DAYS = ['월', '화', '수', '목', '금', '토', '일']
const TYPES = ['수업', '시험']
const BUILDINGS = ['E', 'A', 'S', 'M']

const supported = ble.bleSupported()
const connected = ref(false)
const connName = ref('')

const building = ref('E')
const room = ref('')
const unit = ref(1)              // 1=단일/앞문, 2=뒷문 (같은 호수 2대 구분)
const DOORS = [{ v: 1, t: '단일/앞문' }, { v: 2, t: '뒷문' }]
const rows = ref([])             // {day,start,end,subject,professor,type}

const busy = ref(false)
const log = ref([])              // {ok, msg}
const oldId = ref(null)          // 연결 시 ESP가 가진 기존 id(이름 변경 시 서버에서 삭제용)

const roomId = computed(() => (building.value && room.value ? `${building.value}${room.value}` : ''))

function addLog(ok, msg) { log.value.push({ ok, msg }) }

// 연결이 끊기면 버튼 비활성 + 안내 (GATT 끊김/거리/전원 등)
ble.onDisconnect(() => {
  if (!connected.value) return
  connected.value = false
  addLog(false, '연결이 끊어졌습니다. 다시 연결하세요.')
})

async function doConnect() {
  try {
    connName.value = await ble.connect()
    connected.value = true
    addLog(true, `연결됨: ${connName.value}`)
    const ident = await ble.readIdentity()       // 기존 정체성(이름 변경 감지용)
    oldId.value = ident.id
    if (ident.id) {
      addLog(true, `기존 정체성: ${ident.id}${ident.unit > 1 ? ` (뒷문)` : ''}`)
      if (!building.value || !room.value) { building.value = ident.building; room.value = String(ident.room) }
      unit.value = ident.unit || 1
    }
  } catch (e) { addLog(false, `연결 실패: ${e.message}`) }
}

// 시간표 행 편집
function addRow() {
  rows.value.push({ day: '월', start: '09:00', end: '10:00', subject: '', professor: '', type: '수업' })
}
function delRow(i) { rows.value.splice(i, 1) }

// JSON 파일 불러오기 → 편집기 채움
function importFile(ev) {
  const f = ev.target.files[0]
  if (!f) return
  const reader = new FileReader()
  reader.onload = () => {
    try {
      const doc = JSON.parse(reader.result)
      if (doc.building) building.value = doc.building
      if (doc.room) room.value = String(doc.room)
      const out = []
      for (const d of DAYS) {
        for (const s of (doc.schedule?.[d] || [])) {
          out.push({ day: d, start: s.start || '', end: s.end || '',
                     subject: s.subject || '', professor: s.professor || '', type: s.type || '수업' })
        }
      }
      rows.value = out
      addLog(true, `불러오기: ${roomId.value || '?'} · ${out.length}개 슬롯`)
    } catch (e) { addLog(false, `JSON 파싱 실패: ${e.message}`) }
  }
  reader.readAsText(f)
  ev.target.value = ''
}

function buildDoc() {
  const schedule = {}
  for (const d of DAYS) schedule[d] = []
  for (const r of rows.value) {
    (schedule[r.day] || (schedule[r.day] = [])).push(
      { start: r.start, end: r.end, subject: r.subject, professor: r.professor, type: r.type })
  }
  for (const d of DAYS) schedule[d].sort((a, b) => a.start.localeCompare(b.start))
  return { building: building.value, room: String(room.value), schedule }
}

async function transmit() {
  if (!ble.isConnected()) { addLog(false, '먼저 BLE 연결을 하세요.'); return }
  if (!building.value || !room.value) { addLog(false, '강의실(건물+호수)을 입력하세요.'); return }
  busy.value = true
  log.value = []
  const id = roomId.value
  const doc = buildDoc()
  try {
    await ble.setRoom(building.value, parseInt(room.value, 10), unit.value); addLog(true, `정체성 ${id}${unit.value > 1 ? ' (뒷문)' : ''} 전송`)
    await ble.uploadSchedule(JSON.stringify(doc));               addLog(true, `시간표 업로드(${rows.value.length}슬롯)`)
    const ep = await ble.setTime();                              addLog(true, `시간 동기 ${new Date(ep * 1000).toLocaleString('ko-KR')}`)
    await ble.testRender();                                      addLog(true, '테스트 표시 요청')
    // 서버: 자동 등록 + 마스터 저장
    try {
      await api.addDevice({ id, building: building.value, floor: Math.floor(parseInt(room.value, 10) / 100),
                            room: parseInt(room.value, 10), name: `${id} 강의실`, unit: unit.value })
      addLog(true, `서버 등록 ${id} (유닛 ${unit.value})`)
    } catch (e) { addLog(true, `서버 등록 생략(${e.message.slice(0, 40)})`) }   // 409 등은 무시
    await api.putSchedule(id, doc);                              addLog(true, '서버 시간표 저장')
    // 이름(id)이 바뀌었으면 옛 id를 서버에서 삭제(고아 항목 제거)
    if (oldId.value && oldId.value !== id) {
      try { await api.deleteDevice(oldId.value); addLog(true, `옛 항목 삭제 ${oldId.value}`) }
      catch (e) { addLog(false, `옛 항목 삭제 실패(${e.message.slice(0, 30)})`) }
    }
    oldId.value = id                                             // 이후 재전송 대비 갱신
    addLog(true, '✓ 초기설정 완료')
  } catch (e) { addLog(false, `전송 실패: ${e.message}`) } finally { busy.value = false }
}
</script>

<template>
  <div class="setup page">
    <h2>초기설정 (BLE)</h2>
    <p v-if="!supported" class="warn card">
      이 브라우저는 Web Bluetooth 미지원입니다. <b>Android Chrome + HTTPS</b> 환경에서 열어주세요.
    </p>

    <template v-else>
      <!-- 1. 연결 -->
      <section class="card">
        <button class="primary block" @click="doConnect">
          {{ connected ? `연결됨: ${connName}` : 'BLE 기기 연결' }}
        </button>
      </section>

      <!-- 2. 강의실 -->
      <section class="card room-card">
        <div class="field">
          <label>건물</label>
          <select v-model="building"><option v-for="b in BUILDINGS" :key="b">{{ b }}</option></select>
        </div>
        <div class="field">
          <label>호수</label>
          <input v-model="room" placeholder="806" inputmode="numeric" />
        </div>
        <div class="field">
          <label>도어</label>
          <select v-model.number="unit"><option v-for="d in DOORS" :key="d.v" :value="d.v">{{ d.t }}</option></select>
        </div>
        <div class="field id-field">
          <label>식별자</label>
          <span class="id">{{ roomId || '—' }}{{ unit > 1 ? '-2' : '' }}</span>
        </div>
        <label class="file chip">📂 JSON 불러오기
          <input type="file" accept=".json,application/json" @change="importFile" hidden />
        </label>
      </section>

      <!-- 3. 시간표 편집 -->
      <section class="card">
        <div class="bar"><h3>시간표</h3><button @click="addRow">+ 행 추가</button></div>
        <table class="r-table">
          <thead><tr><th>요일</th><th>시작</th><th>종료</th><th>과목명</th><th>교수</th><th>유형</th><th>작업</th></tr></thead>
          <tbody>
            <tr v-for="(r, i) in rows" :key="i">
              <td data-label="요일"><select v-model="r.day"><option v-for="d in DAYS" :key="d">{{ d }}</option></select></td>
              <td data-label="시작"><input v-model="r.start" class="t" /></td>
              <td data-label="종료"><input v-model="r.end" class="t" /></td>
              <td data-label="과목명"><input v-model="r.subject" /></td>
              <td data-label="교수"><input v-model="r.professor" class="p" /></td>
              <td data-label="유형"><select v-model="r.type"><option v-for="t in TYPES" :key="t">{{ t }}</option></select></td>
              <td class="cell-actions"><button class="sm danger" @click="delRow(i)">삭제</button></td>
            </tr>
            <tr v-if="rows.length === 0"><td colspan="7" class="empty">행을 추가하거나 JSON을 불러오세요.</td></tr>
          </tbody>
        </table>
      </section>

      <!-- 진행 로그 -->
      <ul class="log card" v-if="log.length">
        <li v-for="(l, i) in log" :key="i" :class="{ err: !l.ok }">{{ l.ok ? '✓' : '✗' }} {{ l.msg }}</li>
      </ul>

      <!-- 4. 전송 (폰에선 하단 고정) -->
      <div class="send-bar">
        <button class="primary big block" @click="transmit" :disabled="busy || !connected">
          {{ busy ? '전송 중…' : 'ESP에 전송 (정체성+시간표+시간+테스트)' }}
        </button>
      </div>
    </template>
  </div>
</template>

<style scoped>
.setup { max-width: 900px; }
.setup h2 { font-size: 19px; margin: 6px 0 14px; }
.warn { color: var(--red); }
section.card { margin-bottom: 14px; }
.block { width: 100%; }

.room-card { display: flex; align-items: flex-end; gap: 12px; flex-wrap: wrap; }
.field { display: flex; flex-direction: column; gap: 4px; }
.field label { color: var(--muted); font-size: 12px; }
.field select, .field input { min-width: 90px; }
.id-field .id { font-weight: 700; font-size: 16px; padding: 7px 0; }
.file { margin-left: auto; cursor: pointer; }

.bar { display: flex; align-items: center; gap: 12px; margin-bottom: 10px; }
.bar h3 { margin: 0; font-size: 15px; flex: 1; }
.r-table td input, .r-table td select { width: 100%; }
.r-table td.t input, .r-table td input.t { width: 70px; }
.empty { text-align: center; color: var(--muted); padding: 16px; }

.big { font-size: 15px; padding: 12px 18px; }
.sm { padding: 4px 10px; font-size: 13px; }
.send-bar { margin-top: 14px; }

.log { list-style: none; font-size: 14px; max-height: 220px; overflow-y: auto; }
.log li { padding: 3px 0; color: var(--green); }
.log li.err { color: var(--red); }

@media (max-width: 768px) {
  .room-card { gap: 10px; }
  .field { flex: 1; }
  .field select, .field input { width: 100%; }
  .file { margin-left: 0; flex: 0 0 100%; justify-content: center; }
  /* 전송 버튼 하단 고정 */
  .send-bar {
    position: fixed; left: 0; right: 0; bottom: var(--bottomnav-h); z-index: 35;
    padding: 10px 12px calc(env(safe-area-inset-bottom, 0px) + 10px);
    background: var(--bg); border-top: 1px solid var(--border);
  }
  .setup { padding-bottom: 80px; }
}
</style>
