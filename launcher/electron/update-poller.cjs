const UPDATE_INTERVAL = 60 * 60 * 1000;

// Checking is independent of Play and foreground work. Multiple manual/timed
// checks share one request; a failed check never removes an available update.
function updatePoller(check, deliver, clock = globalThis) {
  let pending = null, stopped = false;
  const refresh = () => {
    if (pending) return pending;
    pending = Promise.resolve().then(check).then(result => {
      if (!stopped) deliver({ result });
      return result;
    }, error => {
      if (!stopped) deliver({ error: error.message });
      throw error;
    }).finally(() => { pending = null; });
    return pending;
  };
  const timer = clock.setInterval(() => { refresh().catch(() => {}); }, UPDATE_INTERVAL);
  refresh().catch(() => {});
  return { refresh, stop() { stopped = true; clock.clearInterval(timer); } };
}
module.exports = { updatePoller, UPDATE_INTERVAL };
