// Build the same remaining route for the scanner and the cave arrows.

// Distance between cave arrows, measured in centimeters along each segment.
const arrowSpacing = 300;
// Keep an arrow off Molly's body as she crosses it.
const minimumLead = 95;
// Leave room for the roughly 52 cm marker in a short remaining path.
const minimumArrowSpan = 55;
// Ignore coincident waypoints and very small path segments.
const minimumSegment = 2;
// Clamp smooth tangents around bends to avoid drawing shortcuts through rock.
const maximumTangentOffset = 28;
// Sample each original path segment with three connected render pieces.
const curvePieces = 3;
// Keep the coarse path distinguishable at the smaller stock scanner resolution.
const dashLength = 215;
const dashGap = 120;
const dashWidth = 0.82;
// Widen the dash spacing on long routes without truncating their destination.
const preferredDashCount = 72;
// Hide the dashed continuation once the precise path already reaches the destination.
const destinationTolerance = 45;

/** Add two Unreal vectors. */
export function add(a, b) {
  return { X: a.X + b.X, Y: a.Y + b.Y, Z: a.Z + b.Z };
}

/** Subtract the second vector from the first. */
function subtract(a, b) {
  return { X: a.X - b.X, Y: a.Y - b.Y, Z: a.Z - b.Z };
}

/** Multiply an Unreal vector by a scalar. */
function scale(v, factor) {
  return { X: v.X * factor, Y: v.Y * factor, Z: v.Z * factor };
}

/** Compute vector length in centimeters. */
function length(v) {
  return Math.hypot(v.X, v.Y, v.Z);
}

/** Compute a dot product without changing coordinate spaces. */
function dot(a, b) {
  return a.X * b.X + a.Y * b.Y + a.Z * b.Z;
}

/** Discard incomplete or non-finite vectors before passing them to Unreal. */
export function isVector(point) {
  return !!point && Number.isFinite(point.X) && Number.isFinite(point.Y) && Number.isFinite(point.Z);
}

/** Project a moving marker onto one ordered segment. */
function progressOnSegment(start, finish, position) {
  const direction = subtract(finish, start);
  const squared = dot(direction, direction);
  return squared > 0 ? Math.max(0, Math.min(1, dot(subtract(position, start), direction) / squared)) : 0;
}

/** Keep the active segment and ordered future segments from one native snapshot. */
export function remaining(points, position, index) {
  if (points.length < 2 || !isVector(position)) return [];
  const first = Math.min(Math.max(index, 0), points.length - 2);
  const start = points[first];
  const end = points[first + 1];
  const phase = progressOnSegment(start, end, position);
  const leading = add(start, scale(subtract(end, start), phase));
  return [leading, ...points.slice(first + 1)];
}

/** Join the precise endpoint to the ordered coarse continuation from the same request. */
export function continuation(precise, coarse, targetIndex) {
  if (precise.length < 2 || coarse.length < 2) return [];
  const end = precise[precise.length - 1];
  if (length(subtract(end, coarse[coarse.length - 1])) <= destinationTolerance) return [];

  // Match in route order and stop the search at the native fine search's target.
  const last = Math.min(Math.max(targetIndex, 1), coarse.length - 1);
  let index = 0;
  let projected = coarse[0];
  for (const point of precise) {
    let bestDistance = Infinity;
    for (let candidate = index; candidate < last; candidate++) {
      const start = coarse[candidate];
      const finish = coarse[candidate + 1];
      const phase = progressOnSegment(start, finish, point);
      const next = add(start, scale(subtract(finish, start), phase));
      const difference = subtract(point, next);
      const distance = dot(difference, difference);
      if (distance < bestDistance) {
        bestDistance = distance;
        index = candidate;
        projected = next;
      }
    }
  }
  return [end, projected, ...coarse.slice(index + 1)];
}

/** Keep the tangent close to the adjacent straight path at sharp bends. */
function tangent(before, start, end, span) {
  if (!before) return scale(subtract(end, start), 0.65);
  const curve = subtract(end, before);
  return scale(curve, Math.min(span * 0.35, maximumTangentOffset) / Math.max(length(curve), 1));
}

/** Calculate the rotation of an X-aligned mesh on a world-space direction. */
function orientation(delta) {
  return {
    Pitch: Math.atan2(delta.Z, Math.hypot(delta.X, delta.Y)) * 180 / Math.PI,
    Yaw: Math.atan2(delta.Y, delta.X) * 180 / Math.PI,
    Roll: 0,
  };
}

/** Sample a bounded Hermite arc between two unmodified native path points. */
function pointOnCurve(start, end, startTangent, endTangent, t) {
  const square = t * t;
  const cube = square * t;
  return add(add(scale(start, 2 * cube - 3 * square + 1), scale(end, -2 * cube + 3 * square)),
    add(scale(startTangent, cube - 2 * square + t), scale(endTangent, cube - square)));
}

/** Place separated dashes along the coarse route without resetting the phase at bends. */
function dashed(points) {
  const spans = points.slice(1).map((point, index) => length(subtract(point, points[index])));
  const total = spans.reduce((sum, span) => sum + (span >= minimumSegment ? span : 0), 0);
  const period = Math.max(dashLength + dashGap, total / preferredDashCount);
  const lit = period * dashLength / (dashLength + dashGap);
  const dashes = [];
  let dashStart = Math.min(period - lit, total * 0.35);
  let segmentStart = 0;
  for (let i = 0; i < spans.length; i++) {
    const span = spans[i];
    if (span < minimumSegment) continue;
    const segmentEnd = segmentStart + span;
    const direction = subtract(points[i + 1], points[i]);
    const rotation = orientation(direction);
    while (dashStart < segmentEnd) {
      const first = Math.max(dashStart, segmentStart);
      const last = Math.min(dashStart + lit, segmentEnd);
      if (last - first >= minimumSegment) {
        const location = add(points[i], scale(direction, (first - segmentStart) / span));
        dashes.push({ location, rotation, length: last - first, width: dashWidth });
      }
      if (dashStart + lit > segmentEnd) break;
      dashStart += period;
    }
    segmentStart = segmentEnd;
  }
  return dashes;
}

/** Return curve pieces and world-space directional arrows. */
export function geometry(points, coarse = []) {
  const strips = [];
  const arrows = [];
  const spans = points.slice(1).map((point, index) => length(subtract(point, points[index])));
  const total = spans.reduce((sum, span) => sum + (span >= minimumSegment ? span : 0), 0);
  let lead = 0;
  let nextArrow = total >= minimumArrowSpan ? Math.min(minimumLead, total / 2) : Infinity;
  for (let index = 0; index < spans.length; index++) {
    const start = points[index];
    const end = points[index + 1];
    const delta = subtract(end, start);
    const span = spans[index];
    if (span < minimumSegment) continue;
    const startTangent = tangent(points[index - 1], start, end, span);
    const endTangent = scale(tangent(points[index + 2], end, start, span), -1);
    let previous = start;
    for (let piece = 1; piece <= curvePieces; piece++) {
      const next = piece === curvePieces ? end : pointOnCurve(start, end, startTangent, endTangent, piece / curvePieces);
      const direction = subtract(next, previous);
      const distance = length(direction);
      if (distance >= 1) strips.push({ location: previous, rotation: orientation(direction), length: distance });
      previous = next;
    }
    if (nextArrow <= lead + span) {
      const rotation = orientation(delta);
      while (nextArrow <= lead + span) {
        const phase = (nextArrow - lead) / span;
        arrows.push({ location: add(start, scale(delta, phase)), rotation });
        nextArrow += arrowSpacing;
      }
    }
    lead += span;
  }
  return { strips, dashes: dashed(coarse), arrows };
}
