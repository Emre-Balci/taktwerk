#include "takt/core/status.hpp"
#include "takt/system/memory.hpp"
#include "test_framework.hpp"

#if !defined(_WIN32)
#include <cerrno>

#include "detail/posix_status.hpp"
#endif

TEST_CASE(memory_configure_allocator_for_rt) {
    const takt::Status status{takt::configure_allocator_for_rt()};
#if defined(__GLIBC__)
    // Sanitizer runtimes replace malloc and may refuse the options.
    CHECK((status == takt::Status::kOk) || (status == takt::Status::kSystemError));
#else
    CHECK(status == takt::Status::kNotSupported);
#endif
}

TEST_CASE(memory_prefault_stack) {
    // Touches several pages, including a size that is not a multiple of a page.
    takt::prefault_stack<takt::kPageSize>();
    takt::prefault_stack<(3U * takt::kPageSize) + 1U>();
    CHECK(true);
}

#if !defined(_WIN32)
TEST_CASE(posix_status_from_errno) {
    using takt::Status;
    using takt::detail::status_from_errno;
    CHECK(status_from_errno(0) == Status::kOk);
    CHECK(status_from_errno(EPERM) == Status::kPermissionDenied);
    CHECK(status_from_errno(EACCES) == Status::kPermissionDenied);
    CHECK(status_from_errno(EROFS) == Status::kPermissionDenied);
    CHECK(status_from_errno(ENOMEM) == Status::kResourceLimit);
    CHECK(status_from_errno(EAGAIN) == Status::kResourceLimit);
    CHECK(status_from_errno(ENOSPC) == Status::kResourceLimit);
    CHECK(status_from_errno(EDQUOT) == Status::kResourceLimit);
    CHECK(status_from_errno(EMFILE) == Status::kResourceLimit);
    CHECK(status_from_errno(ENFILE) == Status::kResourceLimit);
    CHECK(status_from_errno(EFBIG) == Status::kResourceLimit);
    CHECK(status_from_errno(EINVAL) == Status::kInvalidArgument);
    CHECK(status_from_errno(ESRCH) == Status::kInvalidArgument);
    CHECK(status_from_errno(ERANGE) == Status::kInvalidArgument);
    CHECK(status_from_errno(EBADF) == Status::kInvalidArgument);
    CHECK(status_from_errno(EISDIR) == Status::kInvalidArgument);
    CHECK(status_from_errno(ENOTDIR) == Status::kInvalidArgument);
    CHECK(status_from_errno(ENAMETOOLONG) == Status::kInvalidArgument);
    CHECK(status_from_errno(ELOOP) == Status::kInvalidArgument);
    CHECK(status_from_errno(ENOENT) == Status::kNotFound);
    CHECK(status_from_errno(EEXIST) == Status::kAlreadyExists);
    CHECK(status_from_errno(ENOSYS) == Status::kNotSupported);
    CHECK(status_from_errno(ENOTSUP) == Status::kNotSupported);
    CHECK(status_from_errno(EOPNOTSUPP) == Status::kNotSupported);
    CHECK(status_from_errno(EINTR) == Status::kInterrupted);
    CHECK(status_from_errno(ETIMEDOUT) == Status::kTimeout);
    CHECK(status_from_errno(EOVERFLOW) == Status::kOverflow);
    CHECK(status_from_errno(EIO) == Status::kSystemError);
}
#endif
