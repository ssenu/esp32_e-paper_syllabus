<script setup>
import { ref } from 'vue'
import { api } from './api'

const syncing = ref(false)
const syncMsg = ref('')
const syncErr = ref(false)
let timer = null

async function syncTime() {
  syncing.value = true
  syncMsg.value = ''
  try {
    const res = await api.timeBroadcast()
    const t = new Date(res.epoch * 1000).toLocaleTimeString('ko-KR')
    syncMsg.value = `✓ 동기화 ${t}`
    syncErr.value = false
  } catch (e) {
    syncMsg.value = '✗ ' + e.message
    syncErr.value = true
  } finally {
    syncing.value = false
    clearTimeout(timer)
    timer = setTimeout(() => { syncMsg.value = '' }, 5000)
  }
}
</script>

<template>
  <header class="topbar">
    <h1>ePaper 관리</h1>
    <nav class="top-nav">
      <router-link to="/">메인</router-link>
      <router-link to="/setup">초기설정</router-link>
    </nav>
    <div class="spacer"></div>
    <span class="sync-msg" :class="{ err: syncErr }" v-if="syncMsg">{{ syncMsg }}</span>
    <button class="sync-btn" @click="syncTime" :disabled="syncing">
      <span class="sync-full">{{ syncing ? '동기화 중…' : '시간 동기화' }}</span>
      <span class="sync-icon">{{ syncing ? '⏳' : '🕒' }}</span>
    </button>
  </header>

  <main class="content">
    <router-view />
  </main>

  <!-- 폰 전용 하단 탭바 -->
  <nav class="bottom-nav">
    <router-link to="/"><span class="ic">🏠</span><span>메인</span></router-link>
    <router-link to="/setup"><span class="ic">⚙️</span><span>초기설정</span></router-link>
  </nav>
</template>

<style scoped>
.spacer { flex: 1; }
.sync-msg { font-size: 13px; color: var(--green); white-space: nowrap; }
.sync-msg.err { color: var(--red); }
.sync-btn { background: var(--accent); color: #fff; border-color: var(--accent); }
.sync-icon { display: none; }

.content { padding: 14px 16px; }

/* 폰: 상단 nav 숨기고 하단 탭바 표시 */
@media (max-width: 768px) {
  .top-nav { display: none; }
  .sync-full { display: none; }
  .sync-icon { display: inline; font-size: 16px; }
  .sync-msg { font-size: 12px; max-width: 120px; overflow: hidden; text-overflow: ellipsis; }
  .content { padding: 12px 12px calc(var(--bottomnav-h) + 16px); }

  .bottom-nav {
    display: flex; position: fixed; left: 0; right: 0; bottom: 0; z-index: 40;
    height: calc(var(--bottomnav-h) + env(safe-area-inset-bottom, 0px));
    padding-bottom: env(safe-area-inset-bottom, 0px);
    background: var(--panel); border-top: 1px solid var(--border);
    box-shadow: 0 -2px 8px rgba(20,30,50,0.06);
  }
  .bottom-nav a {
    flex: 1; display: flex; flex-direction: column; align-items: center; justify-content: center;
    gap: 2px; text-decoration: none; color: var(--muted); font-size: 12px;
  }
  .bottom-nav a .ic { font-size: 20px; }
  .bottom-nav a.router-link-active { color: var(--accent); font-weight: 600; }
}
</style>
