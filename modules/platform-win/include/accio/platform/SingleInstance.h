#pragma once

// One running copy of the app per user session (F-011).

#include <functional>
#include <memory>
#include <string>

namespace accio::platform {

/// The first object with a given id in a user session is the primary one. A later object with the
/// same id is not primary; creating it tells the primary one to come to the front.
class SingleInstance {
public:
    /// \p id names the app (letters, digits, '.', '-', '_'; other characters are replaced).
    /// \p onActivate is called on a private thread of this object each time another copy starts;
    /// it may be empty. It is never called on a non-primary object.
    explicit SingleInstance(const std::wstring &id, std::function<void()> onActivate = {});
    /// Stops the private thread and waits for it.
    ~SingleInstance();

    SingleInstance(const SingleInstance &) = delete;
    SingleInstance &operator=(const SingleInstance &) = delete;

    bool isPrimary() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace accio::platform
