// Pushes arrive empty: ask the server what happened, then show it. A notification must always be shown.
const floorName = f => f === 0 ? 'ground floor' : f === 1 ? 'first floor' : f < 0 ? `basement ${-f}` : `floor ${f}`;
const TEXT = { sos: f => `Emergency button pressed near ${floorName(f)}`, stuck: f => `Cabin stuck between floors near ${floorName(f)}`,
  shaft_open: f => `Danger: door open without the cabin on ${floorName(f)}`, door_open: f => `Door left open on ${floorName(f)}, please close it`,
  maint: () => 'The lift is running rougher than normal: book maintenance', offline: () => 'Lift monitor went offline',
  sensor_lost: () => 'Cabin sensors stopped answering', door_lost: f => `Door unit not reporting on ${floorName(f)}` };
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('push', e => e.waitUntil((async () => {
  let body = 'Open the app to see the alert', tag = 'alert';
  try {
    const { token } = await (await (await caches.open('cfg')).match('/cfg')).json();
    const a = await (await fetch('/api/alert', { headers: { authorization: 'Bearer ' + token } })).json();
    if (TEXT[a.e]) { body = TEXT[a.e](a.floor); tag = a.sk; }
  } catch { /* the generic text still gets shown */ }
  await self.registration.showNotification('Asanseer Guard', { body, tag, icon: '/icon-192.png', badge: '/icon-192.png' });
})()));
self.addEventListener('notificationclick', e => { e.notification.close(); e.waitUntil(self.clients.matchAll({ type: 'window' }).then(c => c[0] ? c[0].focus() : self.clients.openWindow('/'))); });
