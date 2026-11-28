#ifndef EPOCANVA_BACKEND_LEARNING_ACCESS_H_
#define EPOCANVA_BACKEND_LEARNING_ACCESS_H_

#include "../data_store/windows_learning_repository.h"
#include <functional>

namespace epocanva::backend {
// Internal worker-call policy; never part of the public C ABI. The executor owns
// the async queue. A scope carries the startup consent generation and a live,
// revocable field capability. Neither callback nor caller pointers escape it.
struct LearningAccess {
  learning::Authorization authorization;
  std::function<bool()> current;
  bool allowed() const { return current && current(); }
};
inline thread_local const LearningAccess* active_learning_access = nullptr;
class ScopedLearningAccess {
 public:
  explicit ScopedLearningAccess(const LearningAccess& access)
      : previous_(active_learning_access) { active_learning_access = &access; }
  ~ScopedLearningAccess() { active_learning_access = previous_; }
  ScopedLearningAccess(const ScopedLearningAccess&) = delete;
  ScopedLearningAccess& operator=(const ScopedLearningAccess&) = delete;
 private:
  const LearningAccess* previous_;
};
}  // namespace epocanva::backend
#endif
