// Build the same remaining route for the scanner and the cave arrows.

// Distance between cave arrows, measured in centimeters along each segment.
const arrowSpacing = 300;
// Keep an arrow off Molly's body as she crosses it.
const minimumLead = 95;
// Clamp smooth tangents around bends to avoid drawing shortcuts through rock.
const maximumTangentOffset = 28;
// Sample each original path segment with three connected render pieces.
const curvePieces = 3;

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

/** Return curve pieces and world-space directional arrows. */
export function geometry(points) {
  const strips = [];
  const arrows = [];
  let lead = 0;
  let nextArrow = minimumLead;
  for (let index = 0; index + 1 < points.length; index++) {
    const start = points[index];
    const end = points[index + 1];
    const delta = subtract(end, start);
    const span = length(delta);
    if (span < 2) continue;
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
  return { strips, arrows };
}
