# Design Engineering Details

## CSS Transform & Clip-Path Patterns

- **Percentage translate**: `translateY(100%)` and `translateY(-100%)` move an element by its own height regardless of content size (drawers, toasts).
- **Scale includes children**: `scale(0.97)` scales icons, text, and borders together without layout reflow.
- **3D transforms**: Combine `rotateX()`, `rotateY()`, and `translateZ()` inside `transform-style: preserve-3d`.
- **Inset clip-path**: `clip-path: inset(top right bottom left)` reveals or masks hardware-accelerated overlays without layout shifts.
  - **Seamless tab active pill**: Duplicate the tab list styled as active and animate `clip-path: inset(...)` over the active item so text and fill cross the boundary cleanly.
  - **Hold-to-delete**: Transition overlay from `inset(0 100% 0 0)` to `inset(0 0 0 0)` over `2s linear` on `:active`, snapping back in `200ms ease-out` on release.
  - **Scroll reveal / comparison slider**: Animate `inset(0 0 100% 0)` to `inset(0 0 0 0)` on viewport entry (`once: true`), or bind right inset to pointer drag.

## Gesture and Drag Interactions

- **Velocity dismissal**: Dismiss when `Math.abs(swipeAmount) >= SWIPE_THRESHOLD || Math.abs(swipeAmount) / elapsedMs > 0.11` so quick flicks succeed without full travel.
- **Boundary damping**: Apply progressive friction when dragging past bounds instead of hard clamping.
- **Pointer capture & multi-touch**: Capture pointer events on drag start and ignore secondary touch points while `isDragging` is true so finger switches never jump position.

## Performance & Motion Library Rules

- **No inherited CSS variable updates during drag**: Updating `--swipe-amount` on a parent recalculates styles across every child. Write `element.style.transform` directly.
- **Motion / Framer Motion**: Shorthand `x`, `y`, `scale` run on main-thread `requestAnimationFrame` and drop frames during page loads. Pass `transform: "translateX(100px)"` or use CSS transitions / WAAPI (`element.animate(...)`) for compositor execution.
- **Springs**: Use springs (`{ type: "spring", duration: 0.5, bounce: 0.2 }` or `{ mass: 1, stiffness: 100, damping: 10 }`) for interruptible gestures, drag momentum, and spring-interpolated pointer tracking (`useSpring`). Keep bounce `0` for standard UI and `0.1–0.3` for drag/playful motion.

## Component Craft & Debugging

- **Sonner defaults**: Zero-config adoption, cohesive timing, pause timers on hidden tab, fill hover gaps between stacked items with pseudo-elements, and asymmetric timing (deliberate press, fast release).
- **Stagger**: Keep stagger steps `30–80ms` and never block pointer interaction during entrance.
- **Debugging**: Inspect motion at 20% speed or frame-by-frame in DevTools Animations panel to verify origin, color overlap, and property sync; test touch gestures on physical devices.
