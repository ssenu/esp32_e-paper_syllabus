import { defineConfig } from 'vite'
import vue from '@vitejs/plugin-vue'

// 개발 중 /api 호출을 FastAPI(8000)로 프록시. 빌드 결과는 FastAPI가 정적 서빙.
export default defineConfig({
  plugins: [vue()],
  server: {
    host: true,            // LAN 노출 (폰 테스트용)
    proxy: {
      '/api': 'http://localhost:8000',
    },
  },
  build: {
    outDir: 'dist',
  },
})
