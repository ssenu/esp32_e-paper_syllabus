<script setup>
import { ref, watch } from 'vue'
import { api } from '../api'

const props = defineProps({
  selectedIds: { type: Array, default: () => [] },
})

const groups = ref([])
const dirty = ref(false)   // 추가/삭제 발생 → 비워도 전송 가능

async function reload() {
  groups.value = props.selectedIds.length ? await api.examPeriods(props.selectedIds) : []
  dirty.value = false
}
watch(() => props.selectedIds, reload, { immediate: true })

// ─── 추가 폼 ────────────────────────────────────────────────
const adding = ref(false)
const ds = ref('')
const de = ref('')
function openAdd() { adding.value = true; ds.value = de.value = '' }
function cancel() { adding.value = false; ds.value = de.value = '' }

async function save() {
  if (props.selectedIds.length === 0) { alert('강의실을 먼저 선택하세요.'); return }
  if (!ds.value || !de.value) { alert('시작일·종료일을 입력하세요.'); return }
  if (de.value < ds.value) { alert('종료일이 시작일보다 빠릅니다.'); return }
  await api.addExamPeriods({ rooms: props.selectedIds, date_start: ds.value, date_end: de.value })
  await reload()
  dirty.value = true
  cancel()
}

async function delGroup(g) {
  if (!confirm(`${g.date_start}~${g.date_end} (${g.rooms.join(', ')}) 시험기간 삭제?`)) return
  await Promise.all(g.ids.map((id) => api.delExamPeriod(id)))
  await reload()
  dirty.value = true
}

const sending = ref(false)
async function transmit() {
  if (props.selectedIds.length === 0) return
  const msg = groups.value.length === 0
    ? `선택 ${props.selectedIds.length}개 강의실의 시험기간을 비웁니다(ESP에서 삭제). 진행할까요?`
    : `선택 ${props.selectedIds.length}개 강의실에 시험기간을 LoRa로 전송할까요?`
  if (!confirm(msg)) return
  sending.value = true
  try {
    const res = await api.sendExams(props.selectedIds)
    if (res.ok) dirty.value = false
    alert(res.ok ? '시험기간 전송 완료' : '일부 실패: ' + res.sent.map((s) => `${s.room}:${s.result?.status_name}`).join(', '))
  } catch (e) { alert('전송 실패: ' + e.message) } finally { sending.value = false }
}

const md = (s) => (s ? s.slice(5).replace('-', '/') : '')   // 2026-08-01 → 08/01
const roomNum = (id) => id.replace(/^[A-Z]/, '')
</script>

<template>
  <div class="exam">
    <div class="bar">
      <h3>시험기간 설정</h3>
      <button @click="openAdd" :disabled="selectedIds.length === 0 || adding">+ 시험기간 추가</button>
      <button class="primary" @click="transmit"
              :disabled="selectedIds.length === 0 || (groups.length === 0 && !dirty) || sending">
        {{ sending ? '전송 중…' : (groups.length === 0 && dirty ? 'ESP에서 비우기' : 'ESP에 전송') }}
      </button>
    </div>

    <!-- 추가 폼 -->
    <div v-if="adding" class="form">
      <input type="date" v-model="ds" />
      <span>~</span>
      <input type="date" v-model="de" />
      <span class="target">
        대상:
        <b v-if="selectedIds.length">{{ selectedIds.map(roomNum).join(', ') }}</b>
        <i v-else class="hint">강의실을 먼저 선택하세요</i>
      </span>
      <button class="primary sm" @click="save" :disabled="selectedIds.length === 0">저장</button>
      <button class="sm" @click="cancel">취소</button>
    </div>

    <div v-if="groups.length === 0" class="empty">설정된 시험기간이 없습니다.</div>
    <ul v-else class="groups">
      <li v-for="(g, i) in groups" :key="i">
        <span class="period">{{ md(g.date_start) }} ~ {{ md(g.date_end) }}</span>
        <span class="rooms">{{ g.rooms.map(roomNum).join(', ') }}</span>
        <button class="sm danger" @click="delGroup(g)">삭제</button>
      </li>
    </ul>
  </div>
</template>

<style scoped>
.exam { background: var(--panel); border: 1px solid var(--border); border-radius: var(--radius); box-shadow: var(--shadow); padding: 12px; }
.bar { display: flex; align-items: center; gap: 10px; margin-bottom: 10px; flex-wrap: wrap; }
.bar h3 { margin: 0; font-size: 15px; flex: 1; }
.form {
  display: flex; align-items: center; gap: 8px; flex-wrap: wrap;
  background: #fffdf2; border: 1px solid var(--border); border-radius: var(--radius-sm);
  padding: 10px 12px; margin-bottom: 10px;
}
.target { color: var(--muted); font-size: 14px; }
.target b { color: var(--text); }
.hint { color: var(--red); font-style: normal; }
.empty { color: var(--muted); font-size: 14px; padding: 6px 0; }
.groups { list-style: none; margin: 0; padding: 0; }
.groups li { display: flex; align-items: center; gap: 12px; padding: 10px 0; border-bottom: 1px solid var(--border); flex-wrap: wrap; }
.groups li:last-child { border-bottom: none; }
.period { font-weight: 600; min-width: 120px; }
.rooms { flex: 1; color: var(--text); min-width: 120px; }
.sm { padding: 4px 10px; font-size: 13px; }

@media (max-width: 768px) {
  .bar h3 { flex: 0 0 100%; }
  .bar button { flex: 1; }
  .form { flex-direction: column; align-items: stretch; }
  .form input[type="date"] { width: 100%; }
  .form .target { order: 3; }
  .groups li .period { flex: 0 0 100%; }
}
</style>
