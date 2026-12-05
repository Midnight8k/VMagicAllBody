// One Euro filter (Casiez et al. 2012): low lag when moving fast, strong smoothing when still.

export class OneEuro {
  constructor(minCutoff = 1.5, beta = 6, dCutoff = 1) {
    this.minCutoff = minCutoff;
    this.beta = beta;
    this.dCutoff = dCutoff;
    this.reset();
  }

  reset() {
    this.t = null;
    this.x = 0;
    this.dx = 0;
  }

  static alpha(cutoff, dt) {
    const tau = 1 / (2 * Math.PI * cutoff);
    return 1 / (1 + tau / dt);
  }

  filter(x, t) {
    if (this.t === null) {
      this.t = t;
      this.x = x;
      this.dx = 0;
      return x;
    }
    const dt = Math.max(1e-3, t - this.t);
    this.t = t;
    const dx = (x - this.x) / dt;
    this.dx += OneEuro.alpha(this.dCutoff, dt) * (dx - this.dx);
    const cutoff = this.minCutoff + this.beta * Math.abs(this.dx);
    this.x += OneEuro.alpha(cutoff, dt) * (x - this.x);
    return this.x;
  }
}

/** Filters an array of {x,y,z} points component-wise. */
export class LandmarkFilter {
  constructor(count, minCutoff, beta) {
    this.filters = Array.from({ length: count * 3 }, () => new OneEuro(minCutoff, beta));
  }

  setParams(minCutoff, beta) {
    for (const f of this.filters) {
      f.minCutoff = minCutoff;
      f.beta = beta;
    }
  }

  reset() {
    for (const f of this.filters) f.reset();
  }

  apply(points, t) {
    const out = new Array(points.length);
    for (let i = 0; i < points.length; i++) {
      const p = points[i];
      const k = i * 3;
      out[i] = {
        x: this.filters[k].filter(p.x, t),
        y: this.filters[k + 1].filter(p.y, t),
        z: this.filters[k + 2].filter(p.z, t),
      };
    }
    return out;
  }
}
