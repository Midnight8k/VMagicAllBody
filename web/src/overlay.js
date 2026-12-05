// Draws the detected landmarks over the camera preview (in raw image coordinates;
// the preview container is CSS-mirrored when mirror mode is on).

const POSE_EDGES = [
  [11, 12], [11, 13], [13, 15], [12, 14], [14, 16], [11, 23], [12, 24], [23, 24],
  [23, 25], [25, 27], [27, 29], [29, 31], [27, 31], [24, 26], [26, 28], [28, 30], [30, 32], [28, 32],
  [15, 17], [15, 19], [17, 19], [16, 18], [16, 20], [18, 20],
];
const HAND_EDGES = [
  [0, 1], [1, 2], [2, 3], [3, 4], [0, 5], [5, 6], [6, 7], [7, 8], [5, 9], [9, 10], [10, 11], [11, 12],
  [9, 13], [13, 14], [14, 15], [15, 16], [13, 17], [0, 17], [17, 18], [18, 19], [19, 20],
];
const FACE_SAMPLE_STEP = 6;

export function drawOverlay(canvas, video, res) {
  const w = video.videoWidth;
  const h = video.videoHeight;
  if (!w || !h) return;
  if (canvas.width !== w || canvas.height !== h) {
    canvas.width = w;
    canvas.height = h;
  }
  const ctx = canvas.getContext('2d');
  ctx.clearRect(0, 0, w, h);
  const lw = Math.max(2, w / 400);

  const lines = (pts, edges, color, minVis = 0) => {
    ctx.strokeStyle = color;
    ctx.lineWidth = lw;
    ctx.beginPath();
    for (const [a, b] of edges) {
      const p = pts[a];
      const q = pts[b];
      if ((p.visibility ?? 1) < minVis || (q.visibility ?? 1) < minVis) continue;
      ctx.moveTo(p.x * w, p.y * h);
      ctx.lineTo(q.x * w, q.y * h);
    }
    ctx.stroke();
  };
  const dots = (pts, color, r, step = 1) => {
    ctx.fillStyle = color;
    for (let i = 0; i < pts.length; i += step) {
      ctx.beginPath();
      ctx.arc(pts[i].x * w, pts[i].y * h, r, 0, Math.PI * 2);
      ctx.fill();
    }
  };

  const pose = res.pose?.landmarks?.[0];
  if (pose) lines(pose, POSE_EDGES, 'rgba(106,168,255,0.9)', 0.5);
  for (const hand of res.hands?.landmarks ?? []) {
    lines(hand, HAND_EDGES, 'rgba(79,209,139,0.95)');
    dots(hand, '#fff', lw * 0.9);
  }
  const face = res.face?.faceLandmarks?.[0];
  if (face) dots(face, 'rgba(240,181,74,0.7)', lw * 0.5, FACE_SAMPLE_STEP);
}
