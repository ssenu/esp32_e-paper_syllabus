<script setup>
import { ref, computed } from 'vue'

const props = defineProps({
  rows: { type: Array, default: () => [] },
  selectedIds: { type: Array, default: () => [] },
})
const emit = defineEmits(['save', 'delete'])

const columns = [
  { key: 'room', label: '호수' },
  { key: 'day', label: '요일' },
  { key: 'start', label: '시작' },
  { key: 'end', label: '종료' },
  { key: 'subject', label: '과목명' },
  { key: 'professor', label: '교수' },
  { key: 'type', label: '유형' },
]
const DAYS = ['월', '화', '수', '목', '금', '토', '일']
const DAY_ORDER = { 월: 1, 화: 2, 수: 3, 목: 4, 금: 5, 토: 6, 일: 7 }
const TYPES = ['수업', '시험']

const sortKey = ref('room')
const sortDir = ref(1)
function sortBy(key) {
  if (sortKey.value === key) sortDir.value *= -1
  else { sortKey.value = key; sortDir.value = 1 }
}
function cmp(a, b, key) {
  if (key === 'day') return (DAY_ORDER[a.day] || 0) - (DAY_ORDER[b.day] || 0)
  return String(a[key] ?? '').localeCompare(String(b[key] ?? ''), 'ko')
}
const sorted = computed(() => {
  const arr = [...props.rows]
  arr.sort((a, b) => {
    const p = cmp(a, b, sortKey.value) * sortDir.value
    return p !== 0 ? p : (cmp(a, b, 'room') || cmp(a, b, 'day') || cmp(a, b, 'start'))
  })
  return arr
})

// ─── 편집 상태 ───────────────────────────────────────────────
const rowKey = (r) => `${r.room}|${r.day}|${r.start}`
const editKey = ref(null)            // 편집 중인 행 키, '__new__' = 새 행
const draft = ref(null)
const oldRef = ref(null)             // 수정 전 식별자(룸/요일/시작)

function startEdit(r) {
  editKey.value = rowKey(r)
  oldRef.value = { room: r.room, day: r.day, start: r.start }
  draft.value = { ...r }
}
function startAdd() {
  editKey.value = '__new__'
  oldRef.value = null
  draft.value = {
    room: props.selectedIds[0] || '',
    day: '월', start: '09:00', end: '10:00',
    subject: '', professor: '', type: '수업',
  }
}
function cancel() { editKey.value = null; draft.value = null; oldRef.value = null }

function valid(d) {
  return d.room && d.day && /^\d{2}:\d{2}$/.test(d.start) && /^\d{2}:\d{2}$/.test(d.end)
}
function save() {
  const d = draft.value
  if (!valid(d)) { alert('호수·요일·시작·종료(HH:MM)를 확인하세요.'); return }
  emit('save', { old: oldRef.value, next: { ...d } })
  cancel()
}
function remove(r) {
  if (!confirm(`삭제: ${r.room} ${r.day} ${r.start} ${r.subject}?`)) return
  emit('delete', { room: r.room, day: r.day, start: r.start })
}
</script>

<template>
  <div class="st">
    <div class="st-bar">
      <button @click="startAdd" :disabled="selectedIds.length === 0">+ 행 추가</button>
    </div>
    <div class="table-wrap">
      <table class="r-table">
        <thead>
          <tr>
            <th v-for="c in columns" :key="c.key" @click="sortBy(c.key)">
              {{ c.label }}
              <span class="arrow" v-if="sortKey === c.key">{{ sortDir === 1 ? '▲' : '▼' }}</span>
            </th>
            <th class="actions">작업</th>
          </tr>
        </thead>
        <tbody>
          <!-- 새 행 편집 -->
          <tr v-if="editKey === '__new__'" class="editing">
            <td data-label="호수">
              <select v-model="draft.room">
                <option v-for="id in selectedIds" :key="id" :value="id">{{ id }}</option>
              </select>
            </td>
            <td data-label="요일"><select v-model="draft.day"><option v-for="d in DAYS" :key="d">{{ d }}</option></select></td>
            <td data-label="시작"><input v-model="draft.start" class="t" placeholder="09:00" /></td>
            <td data-label="종료"><input v-model="draft.end" class="t" placeholder="10:00" /></td>
            <td data-label="과목명"><input v-model="draft.subject" /></td>
            <td data-label="교수"><input v-model="draft.professor" class="p" /></td>
            <td data-label="유형"><select v-model="draft.type"><option v-for="t in TYPES" :key="t">{{ t }}</option></select></td>
            <td class="actions cell-actions">
              <button class="primary sm" @click="save">저장</button>
              <button class="sm" @click="cancel">취소</button>
            </td>
          </tr>

          <template v-for="r in sorted" :key="rowKey(r)">
            <tr v-if="editKey === rowKey(r)" class="editing">
              <td data-label="호수"><select v-model="draft.room"><option v-for="id in selectedIds" :key="id" :value="id">{{ id }}</option></select></td>
              <td data-label="요일"><select v-model="draft.day"><option v-for="d in DAYS" :key="d">{{ d }}</option></select></td>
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
              <td data-label="요일">{{ r.day }}</td>
              <td data-label="시작">{{ r.start }}</td>
              <td data-label="종료">{{ r.end }}</td>
              <td data-label="과목명" class="subj">{{ r.subject }}</td>
              <td data-label="교수">{{ r.professor }}</td>
              <td data-label="유형"><span class="tag" :class="r.type === '시험' ? 'exam' : 'class'">{{ r.type }}</span></td>
              <td class="actions cell-actions">
                <button class="sm" @click="startEdit(r)">수정</button>
                <button class="sm danger" @click="remove(r)">삭제</button>
              </td>
            </tr>
          </template>

          <tr v-if="sorted.length === 0 && editKey !== '__new__'">
            <td :colspan="columns.length + 1" class="empty">선택된 강의실의 시간표가 없습니다.</td>
          </tr>
        </tbody>
      </table>
    </div>
  </div>
</template>

<style scoped>
.st { background: var(--panel); border: 1px solid var(--border); border-radius: var(--radius); box-shadow: var(--shadow); padding: 12px; }
.st-bar { margin-bottom: 10px; }
.table-wrap { overflow-x: auto; }
.r-table th { cursor: pointer; user-select: none; position: sticky; top: 0; }
.r-table th.actions { cursor: default; }
.r-table th:not(.actions):hover { background: var(--accent-soft); }
.arrow { color: var(--accent); font-size: 11px; }
.r-table td { white-space: nowrap; }
.r-table td.subj { white-space: normal; }
.empty { text-align: center; color: var(--muted); padding: 20px; }
.editing { background: #fffdf2; }
.editing input.t { width: 56px; }
.editing input.p { width: 90px; }
.editing input { width: 120px; }
.actions { white-space: nowrap; }
.sm { padding: 4px 10px; font-size: 13px; }

@media (max-width: 768px) {
  .editing input, .editing input.t, .editing input.p { width: 100%; }
  .r-table td { white-space: normal; }
}
</style>
