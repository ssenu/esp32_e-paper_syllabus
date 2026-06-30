import { defineStore } from 'pinia'

// 선택된 강의실(체크박스) 상태 — 라우트 이동에도 유지되도록 스토어에 보관.
export const useSelection = defineStore('selection', {
  state: () => ({ checked: {} }),   // { [deviceId]: true }
  getters: {
    ids: (s) => Object.keys(s.checked).filter((k) => s.checked[k]).sort(),
  },
  actions: {
    setMany(idList, val) {
      for (const id of idList) {
        if (val) this.checked[id] = true
        else delete this.checked[id]
      }
    },
  },
})
