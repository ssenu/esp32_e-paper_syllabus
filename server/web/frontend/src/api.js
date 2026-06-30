// FastAPI 백엔드 호출 래퍼. 동일 오리진(/api) 또는 dev 프록시.
const base = ''

async function req(path, opts = {}) {
  const res = await fetch(base + path, {
    headers: { 'Content-Type': 'application/json' },
    ...opts,
  })
  if (!res.ok) throw new Error(`${res.status} ${await res.text()}`)
  const ct = res.headers.get('content-type') || ''
  return ct.includes('application/json') ? res.json() : res.text()
}

export const api = {
  deviceTree: () => req('/api/devices/tree'),
  devices: () => req('/api/devices'),
  aggregate: (ids) => req(`/api/schedules?ids=${encodeURIComponent(ids.join(','))}`),
  schedule: (id) => req(`/api/schedules/${id}`),
  devices: () => req('/api/devices'),
  addDevice: (device) =>
    req('/api/devices', { method: 'POST', body: JSON.stringify(device) }),
  deleteDevice: (id) => req(`/api/devices/${id}`, { method: 'DELETE' }),
  putSchedule: (id, doc) =>
    req(`/api/schedules/${id}`, { method: 'PUT', body: JSON.stringify(doc) }),
  addSlot: (id, day, slot) =>
    req(`/api/schedules/${id}/slots?day=${encodeURIComponent(day)}`, {
      method: 'POST', body: JSON.stringify(slot),
    }),
  delSlot: (id, day, start) =>
    req(`/api/schedules/${id}/slots?day=${encodeURIComponent(day)}&start=${encodeURIComponent(start)}`, {
      method: 'DELETE',
    }),
  send: (ops, dryRun = false) =>
    req('/api/send', { method: 'POST', body: JSON.stringify({ ops, dry_run: dryRun }) }),

  // 예약(일회성)
  reservations: (ids) => req(`/api/reservations?ids=${encodeURIComponent(ids.join(','))}`),
  addReservations: (payload) =>
    req('/api/reservations', { method: 'POST', body: JSON.stringify(payload) }),
  updateReservation: (id, r) =>
    req(`/api/reservations/${id}`, { method: 'PUT', body: JSON.stringify(r) }),
  delReservation: (id) => req(`/api/reservations/${id}`, { method: 'DELETE' }),

  // 시험기간
  examPeriods: (ids) => req(`/api/exam-periods?ids=${encodeURIComponent(ids.join(','))}`),
  addExamPeriods: (payload) =>
    req('/api/exam-periods', { method: 'POST', body: JSON.stringify(payload) }),
  delExamPeriod: (id) => req(`/api/exam-periods/${id}`, { method: 'DELETE' }),

  // 예약/시험기간 LoRa 전송(룸별 전체 파일)
  sendReservations: (ids, dryRun = false) =>
    req('/api/send/reservations', { method: 'POST', body: JSON.stringify({ ids, dry_run: dryRun }) }),
  sendExams: (ids, dryRun = false) =>
    req('/api/send/exams', { method: 'POST', body: JSON.stringify({ ids, dry_run: dryRun }) }),

  // 수동 시간 동기화(전체 ESP 브로드캐스트)
  timeBroadcast: () => req('/api/time/broadcast', { method: 'POST' }),
}
