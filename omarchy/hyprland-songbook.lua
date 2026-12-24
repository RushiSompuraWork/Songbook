-- Songbook: a floating card near the top-right, as v1's card was.
o.window("^songbook$", {
  float = true,
  size = { 360, 720 },
  move = { "(monitor_w-window_w-40)", "(monitor_h*0.04)" },
})
