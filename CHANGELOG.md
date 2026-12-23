# Changelog

## 1.2.2 — 2026-12-23

Corrections to assignment and reset of the owning types, `tiny::delegate` and
`tiny::delegate_sbo`. Object layout, invocation code and `delegate_ref` are
unchanged.

- Assignment prepares the replacement before destroying the old target. The
  source may now be a callable, or a delegate of the same type, inside the old
  target; it used to be destroyed before it was read.
- A failed copy, conversion or allocation during assignment keeps the old
  target instead of leaving the delegate empty. The same holds when a
  class-specific `operator new` returns null and the assert hook returns.
- While an owner constructs, relocates or destroys its target, that owner stays
  empty: assignment to it from inside the target is refused before the source is
  touched. Such an assignment used to be taken and then overwritten by the
  replacement in progress, and its target was never destroyed.

What changes for existing code:

- Assignment of an owned callable makes one more non-throwing move and uses a
  temporary delegate on the stack. In the Cortex-M4 probe (GCC 14.3) `assign_own`
  grows from 19 to 91 instructions at `-O2` and from 12 to 42 at `-Os`. Keep
  `borrow`, `bind` or a function pointer for frequent rebinding.
- With an assert hook that returns, or in Release, assigning a null function
  pointer of another signature or a null member pointer keeps the old target;
  1.2.1 left the delegate empty. Assign `nullptr` or call `reset()` to clear.

## 1.2.1 — 2026-10-18

- Fixed assignment from callables with restricted copy/move source categories
  when heap fallback is enabled, including mutable-lvalue-only copying and
  volatile-rvalue-only moving. Both owning types now support ordinary assignment
  and replacement from an escaped reference to their entire target consistently
  with their construction/assignment traits.
- With heap fallback disabled, `uses_heap()` now returns `false` directly
  without indirect manager dispatch. Cortex-M code-generation checks cover
  this query as well as the existing invocation and rebinding budgets.
- Clarified the limits of recorded performance results, inline capacity,
  callable allocation costs and compiler devirtualization in the README.

## 1.2.0 — 2026-09-20

- Added `bind_context<&adapter>(context)` to `tiny::delegate_ref` and the
  hybrid `tiny::delegate`. It binds a compile-time free function called as
  `adapter(context, args...)` to one borrowed, stable lvalue context.
- The new binding remains two words in `delegate_ref`; the hybrid stays in its
  existing non-owning mode. No closure, allocation or function-pointer erasure
  is added. `delegate_sbo` remains owning-only and intentionally has no context
  binding API.
- Const contexts, `void` and safe reference results, and derived-to-base
  context adaptation are supported. Temporary contexts, null/non-function
  targets, signature mismatches and temporary-producing reference conversions
  are compile-time errors.
- Runtime, constexpr, negative-compilation and Cortex-M dispatch/rebinding
  checks cover the new binding while retaining the existing ABI sizes and hot
  dispatch budgets.

## 1.1.0 — 2026-09-18

- `tiny::delegate_ref` supports constant initialization from ordinary function
  pointers and inline `[]`/`+[]` captureless lambdas in C++17 and C++20. Targets may
  be ordinary or `noexcept` functions and may read changing runtime data.
- Existing `bind` forms, runtime function assignment, borrowing, empty-call
  policies and ownership APIs retain their contracts. Invocation itself is
  not a constant-expression operation.
- Bare-lambda construction and assignment store the converted function pointer
  without retaining the closure. Capturing lambdas still require an explicit
  borrow or an owning delegate. Base-view copying from derived `delegate_ref`
  objects retains its existing behavior.
- All three types consistently use the implicit function-pointer conversion
  admitted by their constraints. This corrects an owning-type edge case where
  a competing explicit ref-qualified conversion could be selected instead.
  A throwing conversion during assignment preserves the previous binding.
- `delegate_ref` retains its two-word layout (8 bytes on ARM32). ARM checks
  cover direct-function/lambda table placement in `.rodata`, absence of dynamic
  initialization, and the dispatch/rebinding budgets for all three types.
- Dedicated regression tests cover the new construction forms and their
  compatibility, conversion selection and runtime function-pointer APIs of `delegate_ref`,
  `delegate` and `delegate_sbo`.

`delegate` and `delegate_sbo` continue to manage owned objects at runtime.
Their placement construction and non-trivial destructors do not support
constexpr tables; use `delegate_ref` for a static catalog or dispatch table.

For constant initialization, custom assertion hooks must permit constant
evaluation on valid input. GCC 13.3 with UBSan has a function-template pointer
comparison limitation; the existing `bind<&function<Args...>>()` form avoids
it. Tests detect the compiler limitation without disabling sanitizers or
changing the library's null-pointer policy. See [README.md](README.md).

Validation details and contract limits are recorded in [AUDIT.md](AUDIT.md).
