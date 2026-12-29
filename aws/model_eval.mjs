// How big must a change be before the maintenance model notices? 200 simulated elevators per row, up to 60 rough trips each.
// node aws/model_eval.mjs
import { learn, LEARN_TRIPS } from './src/core.mjs';
for (const k of [1.2, 1.3, 1.4, 1.5, 2]) {
  let seed = 7, caught = 0, trips = 0;
  const rnd = () => (seed = seed * 16807 % 2147483647) / 2147483647, gauss = () => Math.sqrt(-2 * Math.log(rnd())) * Math.cos(2 * Math.PI * rnd());
  const ride = q => [20 * q + 2 * gauss(), 60 * q + 8 * gauss(), 9 + 0.7 * gauss()];
  for (let lift = 0; lift < 200; lift++) {
    let m;
    for (let i = 0; i < LEARN_TRIPS + 20; i++) m = learn(m, ride(1)).m;
    for (let i = 1; i <= 60; i++) { const r = learn(m, ride(k)); m = r.m; if (r.raise) { caught++; trips += i; break; } }
  }
  console.log(`+${Math.round(k * 100 - 100)}% rougher: ${caught}/200 caught, after ${(trips / caught).toFixed(1)} trips`);
}
