<script setup>
import { ref, computed, watch } from 'vue'
import { api } from '../api'

const props = defineProps({
  selectedIds: { type: Array, default: () => [] },
})

const rows = ref([])
const columns = [
  { key: 'room', label: '호수' },
  { key: 'date', label: '날짜' },
  { key: 'day', label: '요일' },
  { key: 'start', label: '시작' },
  { key: 'end', label: '종료' },
  { key: 'subject', label: '과목명' },
  { key: 'professor', label: '교수' },
  { key: 'type', label: '유형' },
]
const DAY_ORDER = { 월: 1, 화: 2, 수: 3, 목: 4, 금: 5, 토: 6, 일: 7 }
const TYPES = ['수업', '시험', '휴강', '특강', '빈강의실']

const dirty = ref(false)   // 이 화면에서 추가/삭제 발생 → 비워도 전송 가능
async function reload() {
  rows.value = props.selectedIds.length ? await api.reservations(props.selectedIds) : []
  dirty.value = false      // 새 선택 기준(서버=ESP)으로 리셋
}
watch(() => props.selectedIds, reload, { immediate: true })

// 정렬
const sortKey = ref('date'); const sortDir = ref(1)
function sortBy(k) { sortKey.value === k ? (sortDir.value *= -1) : (sortKey.value = k, sortDir.value = 1) }
function cmp(a, b, k) {
  if (k === 'day') return (DAY_ORDER[a.day] || 0) - (DAY_ORDER[b.day] || 0)
  return String(a[k] ?? '').localeCompare(String(b[k] ?? ''), 'ko')
}
const sorted = computed(() => {
  const arr = [...rows.value]
  arr.sort((a, b) => cmp(a, b, sortKey.value) * sortDir.value
    || cmp(a, b, 'room') || cmp(a, b, 'date') || cmp(a, b, 'start'))
  return arr
})

// 편집
const editId = ref(null)        // 행 id, '__new__' = 새 행
const draft = ref(null)
function startAdd() {
  editId.value = '__new__'
  draft.value = { roomSel: props.selectedIds[0] || '', date: '', start: '09:00', end: '12:00',
                  subject: '', professor: '', type: '휴강' }
}
function startEdit(r) {
  editId.value = r.id
  draft.value = { roomSel: r.room, date: r.date, start: r.start, end: r.end,
                  subject: r.subject, professor: r.professor, type: r.type }
}
function cancel() { editId.value = null; draft.value = null }
function valid(d) {
  return d.roomSel && /^\d{4}-\d{2}-\d{2}$/.test(d.date)
    && /^\d{2}:\d{2}$/.test(d.start) && /^\d{2}:\d{2}$/.test(d.end)
}
async function save() {
  const d = draft.value
  if (!valid(d)) { alert('호수·날짜·시작·종료를 확인하세요.'); return }
  const body = { date: d.date, start: d.start, end: d.end,
                 subject: d.subject, professor: d.professor, type: d.type }
  if (editId.value === '__new__') {
    const rooms = d.roomSel === '*' ? props.selectedIds : [d.roomSel]
    await api.addReservations({ rooms, ...body })
  } else {
    await api.updateReservation(editId.value, { ...body, room: d.roomSel })
  }
  cancel()
  await reload()
  dirty.value = true
}
async function remove(r) {
  if (!confirm(`예약 삭제: ${r.room} ${r.date} ${r.type}?`)) return
  await api.delReservation(r.id)
  await reload()
  dirty.value = true
}

const sending = ref(false)
async function transmit() {
  if (props.selectedIds.length === 0) return
  const msg = rows.value.length === 0
    ? `선택 ${props.selectedIds.length}개 강의실의 예약을 비웁니다(ESP에서 삭제). 진행할까요?`
    : `선택 ${props.selectedIds.length}개 강의실에 예약을 LoRa로 전송할까요?`
  if (!confirm(msg)) return
  sending.value = true
  try {
    const res = await api.sendReservations(props.selectedIds)
    if (res.ok) dirty.value = false
    alert(res.ok ? '예약 전송 완료' : '일부 실패: ' + res.sent.map((s) => `${s.room}:${s.result?.status_name}`).join(', '))
  } catch (e) { alert('전송 실패: ' + e.message) } finally { sending.value = false }
}
</script>

<template>
  <div class="rt">
    <div class="bar">
      <h3>예약 리스트</h3>
      <button @click="startAdd" :disabled="selectedIds.length === 0">+ 예약 추가</button>
      <button class="primary" @click="transmit"
              :disabled="selectedIds.length === 0 || (rows.length === 0 && !dirty) || sending">
        {{ sending ? '전송 중…' : (rows.length === 0 && dirty ? 'ESP에서 비우기' : 'ESP에 전송') }}
      </button>
    </div>
    <div class="table-wrap">
      <table class="r-table">
        <thead>
          <tr>
            <th v-for="c in columns" :key="c.key" @click="sortBy(c.key)">
              {{ c.label }}<span class="arrow" v-if="sortKey === c.key">{{ sortDir === 1 ? '▲' : '▼' }}</span>
            </th>
            <th class="actions">작업</th>
          </tr>
        </thead>
        <tbody>
          <tr v-if="editId === '__new__'" class="editing">
            <td data-label="호수">
              <select v-model="draft.roomSel">
                <option value="*">선택 전체</option>
                <option v-for="id in selectedIds" :key="id" :value="id">{{ id }}</option>
              </select>
            </td>
            <td data-label="날짜"><input type="date" v-model="draft.date" /></td>
            <td data-label="요일" class="muted">—</td>
            <td data-label="시작"><input v-model="draft.start" class="t" /></td>
            <td data-label="종료"><input v-model="draft.end" class="t" /></td>
            <td data-label="과목명"><input v-model="draft.subject" /></td>
            <td data-label="교수"><input v-model="draft.professor" class="p" /></td>
            <td data-label="유형"><select v-model="draft.type"><option v-for="t in TYPES" :key="t">{{ t }}</option></select></td>
            <td class="actions cell-actions">
              <button class="primary sm" @click="save">저장</button>
              <button class="sm" @click="cancel">취소</button>
            </td>
          </tr>

          <template v-for="r in sorted" :key="r.id">
            <tr v-if="editId === r.id" class="editing">
              <td data-label="호수"><select v-model="draft.roomSel"><option v-for="id in selectedIds" :key="id" :value="id">{{ id }}</option></select></td>
              <td data-label="날짜"><input type="date" v-model="draft.date" /></td>
              <td data-label="요일" class="muted">—</td>
              <td data-label="시작"><input v-model="draft.start" class="t" /></td>
              <td data-label="종료"><input v-model="draft.end" class="t" /></td>
              <td data-label="과목명"><input v-model="draft.subject" /></td>
              <td data-label="교수"><input v-model="draft.professor" class="p" /></td>
              <td data-label="유형"><select v-model="draft.type"><option v-for="t in TYPES" :key="t">{{ t }}</option></select></td>
              <td class="actions cell-actions">
                <button class="primary sm" @click="save">저장</button>
                <button class="sm" @click="cancel">취소</button>
              </td>
            </tr>
            <tr v-else>
              <td data-label="호수">{{ r.room }}</td>
              <td data-label="날짜">{{ r.date }}</td>
              <td data-label="요일">{{ r.day }}</td>
              <td data-label="시작">{{ r.start }}</td>
              <td data-label="종료">{{ r.end }}</td>
              <td data-label="과목명" class="subj">{{ r.subject }}</td>
              <td data-label="교수">{{ r.professor }}</td>
              <td data-label="유형"><span class="tag" :class="'t-' + r.type">{{ r.type }}</span></td>
              <td class="actions cell-actions">
                <button class="sm" @click="startEdit(r)">수정</button>
                <button class="sm danger" @click="remove(r)">삭제</button>
              </td>
            </tr>
          </template>

          <tr v-if="sorted.length === 0 && editId !== '__new__'">
            <td :colspan="columns.length + 1" class="empty">선택된 강의실의 예약이 없습니다.</td>
          </tr>
        </tbody>
      </table>
    </div>
  </div>
</template>

<style scoped>
.rt { background: var(--panel); border: 1px solid var(--border); border-radius: var(--radius); box-shadow: var(--shadow); padding: 12px; }
.bar { display: flex; align-items: center; gap: 10px; margin-bottom: 10px; flex-wrap: wrap; }
.bar h3 { margin: 0; font-size: 15px; flex: 1; }
.table-wrap { overflow-x: auto; }
.r-table th { cursor: pointer; user-select: none; }
.r-table th.actions { cursor: default; }
.r-table th:not(.actions):hover { background: var(--accent-soft); }
.arrow { color: var(--accent); font-size: 11px; }
.r-table td { white-space: nowrap; }
.r-table td.subj { white-space: normal; }
.empty { text-align: center; color: var(--muted); padding: 18px; }
.muted { color: var(--muted); }
.tag { background: #eee; }
.tag.t-수업 { background: #e8f0ff; color: var(--accent); }
.tag.t-시험 { background: #fde8e8; color: var(--red); }
.tag.t-휴강 { background: #fff3e0; color: #b35900; }
.tag.t-특강 { background: #e8f0ff; color: var(--accent); }
.tag.t-빈강의실 { background: #eef0f2; color: var(--muted); }
.editing { background: #fffdf2; }
.editing input.t { width: 56px; }
.editing input.p { width: 90px; }
.editing input { width: 120px; }
.sm { padding: 4px 10px; font-size: 13px; }

@media (max-width: 768px) {
  .bar h3 { flex: 0 0 100%; }
  .editing input, .editing input.t, .editing input.p { width: 100%; }
  .r-table td { white-space: normal; }
}
</style>
