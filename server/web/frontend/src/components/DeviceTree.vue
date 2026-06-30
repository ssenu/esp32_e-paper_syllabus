<script setup>
import { ref, reactive, onMounted } from 'vue'
import { api } from '../api'
import { useSelection } from '../stores/selection'

const sel = useSelection()
const checked = sel.checked        // 스토어 상태(라우트 이동에도 유지)

const tree = ref([])
const expanded = reactive({})      // { ['E']: true, ['E-7']: true } — UI 전용

// 체크박스 indeterminate 바인딩용 디렉티브 (v-model로는 불가)
const vIndeterminate = {
  mounted(el, b) { el.indeterminate = b.value },
  updated(el, b) { el.indeterminate = b.value },
}

onMounted(async () => {
  tree.value = await api.deviceTree()
  // 기본: 모두 펼침
  for (const b of tree.value) {
    expanded[b.building] = true
    for (const f of b.floors) expanded[`${b.building}-${f.floor}`] = true
  }
})

function roomsOfFloor(f) { return f.rooms.map((r) => r.id) }
function roomsOfBuilding(b) { return b.floors.flatMap(roomsOfFloor) }

function state(ids) {
  const on = ids.filter((id) => checked[id]).length
  if (on === 0) return 'none'
  if (on === ids.length) return 'all'
  return 'some'
}
function setAll(ids, val) { sel.setMany(ids, val) }

function toggleExpand(key) { expanded[key] = !expanded[key] }
</script>

<template>
  <div class="tree">
    <div class="tree-head">강의실 선택</div>

    <div v-for="b in tree" :key="b.building" class="node building">
      <div class="row">
        <span class="caret" @click="toggleExpand(b.building)">
          {{ expanded[b.building] ? '▾' : '▸' }}
        </span>
        <label>
          <input
            type="checkbox"
            :checked="state(roomsOfBuilding(b)) === 'all'"
            v-indeterminate="state(roomsOfBuilding(b)) === 'some'"
            @change="setAll(roomsOfBuilding(b), $event.target.checked)"
          />
          <b>{{ b.building }}동</b>
        </label>
      </div>

      <div v-show="expanded[b.building]" class="children">
        <div v-for="f in b.floors" :key="f.floor" class="node floor">
          <div class="row">
            <span class="caret" @click="toggleExpand(`${b.building}-${f.floor}`)">
              {{ expanded[`${b.building}-${f.floor}`] ? '▾' : '▸' }}
            </span>
            <label>
              <input
                type="checkbox"
                :checked="state(roomsOfFloor(f)) === 'all'"
                v-indeterminate="state(roomsOfFloor(f)) === 'some'"
                @change="setAll(roomsOfFloor(f), $event.target.checked)"
              />
              {{ f.floor }}층
            </label>
          </div>

          <div v-show="expanded[`${b.building}-${f.floor}`]" class="children rooms">
            <label v-for="r in f.rooms" :key="r.id" class="room chip" :class="{ on: checked[r.id] }">
              <input type="checkbox" v-model="checked[r.id]" />
              {{ r.room }}
            </label>
          </div>
        </div>
      </div>
    </div>
  </div>
</template>

<style scoped>
.tree { padding: 12px; }
.tree-head { font-weight: 600; margin-bottom: 10px; color: var(--muted); font-size: 13px; }
.row { display: flex; align-items: center; gap: 6px; padding: 4px 0; }
.caret { width: 26px; height: 26px; display: inline-flex; align-items: center; justify-content: center;
  text-align: center; color: var(--muted); cursor: pointer; user-select: none; }
.children { margin-left: 14px; }
.rooms { display: flex; flex-wrap: wrap; gap: 8px; padding: 4px 0 10px; }
.room { white-space: nowrap; }
/* 방 칩: 네이티브 체크박스 숨기고 pill 하이라이트 */
.room.chip input { position: absolute; opacity: 0; width: 0; height: 0; }
label { display: inline-flex; align-items: center; gap: 6px; cursor: pointer; }

@media (max-width: 768px) {
  .caret { width: 32px; height: 32px; font-size: 16px; }
  .row > label { padding: 4px 0; }
  .room.chip { padding: 9px 14px; }
}
</style>
