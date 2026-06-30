import { createApp } from 'vue'
import { createPinia } from 'pinia'
import { createRouter, createWebHashHistory } from 'vue-router'
import App from './App.vue'
import MainPage from './pages/MainPage.vue'
import SetupPage from './pages/SetupPage.vue'
import './style.css'

const router = createRouter({
  history: createWebHashHistory(),
  routes: [
    { path: '/', name: 'main', component: MainPage },
    { path: '/setup', name: 'setup', component: SetupPage },
  ],
})

createApp(App).use(createPinia()).use(router).mount('#app')
