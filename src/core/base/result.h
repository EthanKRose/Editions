#pragma once

#include <cassert>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>

namespace de {

// What went wrong, for code that reacts to it. Values are added when something needs them.
enum class ErrorCode : std::uint8_t { InvalidArgument, OutOfMemory, LimitExceeded };

// An expected failure: what happened and where. Owns its strings.
struct Error {
    ErrorCode code;
    std::string message;
    std::string context;
};

// Holds a T or an Error and owns it. Ask ok() first: reading the other side asserts in debug builds and
// throws in release builds.
template <class T> class [[nodiscard]] Result {
public:
    Result(T value) : state_(std::in_place_index<0>, std::move(value)) {}
    Result(Error error) : state_(std::in_place_index<1>, std::move(error)) {}

    bool ok() const { return state_.index() == 0; }
    explicit operator bool() const { return ok(); }

    T& value() & {
        assert(ok());
        return std::get<0>(state_);
    }
    const T& value() const& {
        assert(ok());
        return std::get<0>(state_);
    }
    T&& value() && {
        assert(ok());
        return std::get<0>(std::move(state_));
    }
    const Error& error() const {
        assert(!ok());
        return std::get<1>(state_);
    }

private:
    std::variant<T, Error> state_;
};

// Success with nothing to return, or an Error that it owns.
template <> class [[nodiscard]] Result<void> {
public:
    Result() = default;
    Result(Error error) : state_(std::move(error)) {}

    bool ok() const { return state_.index() == 0; }
    explicit operator bool() const { return ok(); }

    const Error& error() const {
        assert(!ok());
        return std::get<1>(state_);
    }

private:
    std::variant<std::monostate, Error> state_;
};

} // namespace de
