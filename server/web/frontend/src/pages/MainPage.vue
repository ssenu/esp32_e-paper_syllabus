<script setup>
import { ref, computed, watch } from 'vue'
import { api } from '../api'
import { useSelection } from '../stores/selection'
import DeviceTree from '../components/DeviceTree.vue'
import ScheduleTable from '../components/ScheduleTable.vue'
import ExamPeriods from '../components/ExamPeriods.vue'
import ReservationTable from '../components/ReservationTable.vue'

const sel = useSelection()
const selected = computed(() => sel.ids)   // 스토어 기반(라우트 이동에도 유지)
const rows = ref([])
const treeOpen = ref(false)

const pendingOps = ref([])      // 보낼 changeset
const dryRun = ref(false)
const sending = ref(false)
const result = ref(null)        // 전송 결과 패널

async function loadRows() {
  rows.value = selected.value.length ? await api.aggregate(selected.value) : []
}
watch(selected, loadRows, { immediate: true })

function slotOf(d) {
  return { start: d.start, end: d.end, subject: d.subject, professor: d.professor, type: d.type }
}

async function onSave({ old, next }) {
  const moved = old && (old.room !== next.room || old.day !== next.day || old.start !== next.start)
  try {
    if (moved) {
      await api.delSlot(old.room, old.day, old.start)
      pendingOps.value.push({ room: old.room, kind: 'del', day: old.day, start: old.start })
    }
    await api.addSlot(next.room, next.day, slotOf(next))
    pendingOps.value.push({ room: next.room, kind: 'set', day: next.day, ...slotOf(next) })
    await loadRows()
  } catch (e) {
    alert('저장 실패: ' + e.message)
  }
}

async function onDelete({ room, day, start }) {
  try {
    await api.delSlot(room, day, start)
    pendingOps.value.push({ room, kind: 'del', day, start })
    await loadRows()
  } catch (e) {
    alert('삭제 실패: ' + e.message)
  }
}

function clearPending() { pendingOps.value = []; result.value = null }

async function transmit() {
  if (pendingOps.value.length === 0) return
  sending.value = true
  result.value = null
  try {
    const res = await api.send(pendingOps.value, dryRun.value)
    result.value = res
    if (!res.dry_run && res.ok) pendingOps.value = []   // 성공 시 비움
  } catch (e) {
    result.value = { error: e.message }
  } finally {
    sending.value = false
  }
}
</script>

<template>
  <div class="main page">
    <button class="drawer-toggle" @click="treeOpen = true">
      ☰ 강의실 선택 {{ selected.length ? `(${selected.length})` : '' }}
    </button>

    <!-- 폰: 오버레이 / 데스크톱: 좌측 고정 -->
    <div class="backdrop" v-if="treeOpen" @click="treeOpen = false"></div>
    <aside class="left" :class="{ open: treeOpen }">
      <div class="sheet-head">
        <b>강의실 선택</b>
        <button class="sm sheet-close" @click="treeOpen = false">✕</button>
      </div>
      <DeviceTree />
      <button class="primary sheet-apply" @click="treeOpen = false">완료 ({{ selected.length }})</button>
    </aside>

    <section class="right">
      <div class="toolbar">
        <div class="sel-info">
          선택 <b>{{ selected.length }}</b> · 슬롯 <b>{{ rows.length }}</b>
          · 변경 <b :class="{ hot: pendingOps.length }">{{ pendingOps.length }}</b>
        </div>
        <div class="actions">
          <label class="dry"><input type="checkbox" v-model="dryRun" /> dry-run</label>
          <button v-if="pendingOps.length" @click="clearPending">변경 취소</button>
          <button class="primary" :disabled="pendingOps.length === 0 || sending" @click="transmit">
            {{ sending ? '전송 중…' : `전송 (${pendingOps.length})` }}
          </button>
        </div>
      </div>

      <ScheduleTable
        :rows="rows"
        :selected-ids="selected"
        @save="onSave"
        @delete="onDelete"
      />

      <!-- 전송 결과 -->
      <div v-if="result" class="result" :class="{ err: result.error }">
        <div class="result-head">
          <b>전송 결과</b>
          <span v-if="result.dry_run" class="badge dry">DRY-RUN</span>
          <span v-else-if="result.ok" class="badge ok">전체 OK</span>
          <span v-else-if="!result.error" class="badge fail">일부 실패</span>
          <button class="sm" @click="result = null">닫기</button>
        </div>
        <p v-if="result.error" class="err-msg">⚠ {{ result.error }}</p>
        <table v-else class="r-table rtable">
          <thead><tr><th>룸</th><th>요일</th><th>op</th><th>txn</th><th>전송</th><th>결과</th></tr></thead>
          <tbody>
            <tr v-for="(s, i) in result.sent" :key="i">
              <td data-label="룸">{{ s.op.room }}</td>
              <td data-label="요일">{{ s.op.day }}</td>
              <td data-label="op">{{ s.op.kind }}</td>
              <td data-label="txn">{{ s.txn }}</td>
              <td data-label="전송">
                <span v-if="s.chunked" class="badge dry">청크 {{ s.n_chunks }}</span>
                <span v-else class="muted">단일</span>
                <span class="muted"> · {{ s.inner_len }}B</span>
              </td>
              <td data-label="결과">
                <span v-if="result.dry_run" class="muted">—</span>
                <span v-else :class="s.result?.ok ? 'ok-t' : 'fail-t'">
                  {{ s.result?.status_name }}<template v-if="s.result?.attempts">({{ s.result.attempts }})</template><template v-if="s.result?.stage && !s.result?.ok">/{{ s.result.stage }}</template>
                </span>
              </td>
            </tr>
          </tbody>
        </table>
      </div>

      <div class="reservations">
        <ExamPeriods :selected-ids="selected" />
        <ReservationTable :selected-ids="selected" />
      </div>
    </section>
  </div>
</template>

<style scoped>
.main { display: flex; align-items: flex-start; gap: 16px; }
.left {
  width: 250px; flex-shrink: 0;
  background: var(--panel); border: 1px solid var(--border); border-radius: var(--radius);
  box-shadow: var(--shadow); overflow: hidden;
}
.sheet-head, .sheet-apply, .sheet-close { display: none; }
.right { flex: 1; min-width: 0; }

.toolbar {
  display: flex; align-items: center; justify-content: space-between; gap: 10px;
  margin-bottom: 12px; flex-wrap: wrap;
  background: var(--panel); border: 1px solid var(--border); border-radius: var(--radius);
  box-shadow: var(--shadow); padding: 10px 12px;
  position: sticky; top: calc(var(--topbar-h) + 6px); z-index: 10;
}
.sel-info { color: var(--muted); font-size: 14px; }
.sel-info .hot { color: var(--red); font-weight: 700; }
.actions { display: flex; align-items: center; gap: 8px; }
.dry { font-size: 13px; color: var(--muted); display: inline-flex; gap: 4px; align-items: center; }

.result { margin-top: 14px; border: 1px solid var(--border); border-radius: var(--radius); padding: 12px; background: var(--panel); box-shadow: var(--shadow); }
.result.err { border-color: #f0c0c0; }
.result-head { display: flex; align-items: center; gap: 8px; margin-bottom: 8px; }
.badge { font-size: 12px; padding: 2px 9px; border-radius: 999px; }
.badge.ok { background: #e3f5e3; color: var(--green); }
.badge.fail { background: #fde8e8; color: var(--red); }
.badge.dry { background: #eee; color: var(--muted); }
.result-head .sm { margin-left: auto; padding: 4px 10px; }
.rtable { font-size: 13px; }
.ok-t { color: var(--green); }
.fail-t { color: var(--red); }
.err-msg { color: var(--red); }
.muted { color: var(--muted); }

.reservations { margin-top: 22px; display: grid; gap: 18px; }

.drawer-toggle { display: none; }
.backdrop { display: none; }

@media (max-width: 768px) {
  .main { display: block; }
  .drawer-toggle {
    display: block; width: 100%; margin-bottom: 12px;
    background: var(--panel); border: 1px solid var(--border); border-radius: var(--radius);
    box-shadow: var(--shadow); text-align: left; font-weight: 600;
  }
  .backdrop { display: block; position: fixed; inset: 0; z-index: 45; background: rgba(20,30,50,0.4); }
  .left {
    position: fixed; top: 0; left: 0; bottom: 0; width: min(82vw, 320px); z-index: 50;
    border-radius: 0; transform: translateX(-100%); transition: transform 0.22s ease;
    display: flex; flex-direction: column;
  }
  .left.open { transform: translateX(0); }
  .sheet-head {
    display: flex; align-items: center; justify-content: space-between;
    padding: 14px 14px 8px; border-bottom: 1px solid var(--border);
  }
  .sheet-close { display: block; }
  .left :deep(.tree) { flex: 1; overflow-y: auto; }
  .sheet-apply { display: block; margin: 10px 14px calc(env(safe-area-inset-bottom, 0px) + 14px); }
  .toolbar { position: static; }
}
</style>
