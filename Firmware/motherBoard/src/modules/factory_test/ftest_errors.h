// Judges a run of the self-test by the errors of that run only.
//
// The self-test reports in a bitmask that keeps every error since start-up.
// Looking only for NEW bits gave PASS to a fault that was already there: a
// phototherapy lamp with its supply reversed since the cold start, or any
// test repeated after a FAIL.
//
// Pure logic, no hardware: tested on the PC (test/test_factory_test).
#pragma once

// Runs `run` with the bitmask clear and returns the errors it raised. The
// errors that were there before are put back, so the bitmask still holds
// everything seen since start-up.
template <typename Run> long ftest_errors_of_run(long *errors, Run run) {
  const long before = *errors;
  *errors = 0;
  run();
  const long raised = *errors;
  *errors = before | raised;
  return raised;
}
