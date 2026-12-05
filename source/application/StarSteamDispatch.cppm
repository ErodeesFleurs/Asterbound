module;
#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
import std;
import star.format;

namespace Star {
// The flat ReadP2PPacket export writes this SDK-defined eight-byte data record
// through a pointer, never by value. Its constructors/accessors stay local.
static_assert(std::is_trivially_copyable_v<CSteamID>);
static_assert(std::is_standard_layout_v<CSteamID>);
static_assert(sizeof(CSteamID) == sizeof(uint64));

class SteamDispatch;

// Local registrations are never passed to Steam. Only the manual-dispatch C API
// crosses the SDK boundary; this also works with the MSVC-built Windows DLL.
// Intrusive links borrow live registrations. Cancellation unlinks before the
// registration is destroyed and repairs the pump cursor before user delivery.
class SteamRegistration {
public:
    SteamRegistration(SteamRegistration const&) = delete;
    SteamRegistration& operator=(SteamRegistration const&) = delete;
    ~SteamRegistration();
    void cancel();
protected:
    using Payload = std::variant<std::reference_wrapper<CallbackMsg_t const>,
                                 std::reference_wrapper<SteamAPICallCompleted_t const>>;
    using Deliver = std::expected<void, StarException>(SteamRegistration&, Payload const&,
                                                       HSteamPipe);
    SteamRegistration(int callback, Deliver& deliver) : callback_(callback), deliver_(deliver) {}
    void attach(SteamDispatch& dispatch, SteamAPICall_t call = k_uAPICallInvalid);
private:
    friend class SteamDispatch;
    std::optional<std::reference_wrapper<SteamDispatch>> dispatch_;
    std::optional<std::reference_wrapper<SteamRegistration>> previous_;
    std::optional<std::reference_wrapper<SteamRegistration>> next_;
    int callback_;
    SteamAPICall_t call_ = k_uAPICallInvalid;
    std::reference_wrapper<Deliver> deliver_;
};

// Owned by the platform state (or uploader). Pump and register on the UI thread,
// as with the previous SteamAPI_RunCallbacks loop. Registrations must die first.
class SteamDispatch {
public:
    SteamDispatch() = default;
    SteamDispatch(SteamDispatch const&) = delete;
    SteamDispatch& operator=(SteamDispatch const&) = delete;

    [[nodiscard]] std::expected<void, StarException> initialize() {
        SteamAPI_ManualDispatch_Init();
        pipe_ = SteamAPI_GetHSteamPipe();
        if (!pipe_)
            return std::unexpected(StarException("Steam manual dispatch has no active pipe"));
        return {};
    }

    [[nodiscard]] std::expected<void, StarException> run_callbacks() {
        if (!pipe_)
            return std::unexpected(StarException("Steam manual dispatch is not initialized"));
        if (pumping_)
            return {};
        pumping_ = true;
        struct PumpGuard {
            SteamDispatch& dispatch;
            ~PumpGuard() {
                dispatch.cursor_.reset();
                dispatch.pumping_ = false;
                SteamAPI_ReleaseCurrentThreadMemory();
            }
        } pumpGuard{*this};
        SteamAPI_ManualDispatch_RunFrame(pipe_);
        CallbackMsg_t callback;
        while (SteamAPI_ManualDispatch_GetNextCallback(pipe_, &callback)) {
            struct CallbackGuard {
                HSteamPipe pipe;
                ~CallbackGuard() {
                    SteamAPI_ManualDispatch_FreeLastCallback(pipe);
                }
            } callbackGuard{pipe_};

            SteamAPICallCompleted_t completed{};
            bool callResult = callback.m_iCallback == SteamAPICallCompleted_t::k_iCallback;
            if (callResult) {
                if (callback.m_cubParam != sizeof(completed))
                    return std::unexpected(
                        StarException("Invalid Steam asynchronous completion payload size"));
                std::memcpy(&completed, callback.m_pubParam, sizeof(completed));
            }

            // Advance before delivery. Removal of the next registration updates the
            // cursor, so callbacks may cancel themselves or another registration.
            cursor_ = first_;
            while (cursor_) {
                auto& registration = cursor_->get();
                cursor_ = registration.next_;
                std::expected<void, StarException> delivered;
                if (callResult) {
                    if (registration.call_ == completed.m_hAsyncCall &&
                        registration.callback_ == completed.m_iCallback)
                        delivered =
                            registration.deliver_.get()(registration, std::cref(completed), pipe_);
                } else if (registration.call_ == k_uAPICallInvalid &&
                           registration.callback_ == callback.m_iCallback) {
                    delivered =
                        registration.deliver_.get()(registration, std::cref(callback), pipe_);
                }
                if (!delivered)
                    return std::unexpected(std::move(delivered.error()));
            }
        }
        return {};
    }
private:
    friend class SteamRegistration;
    HSteamPipe pipe_ = 0;
    std::optional<std::reference_wrapper<SteamRegistration>> first_;
    std::optional<std::reference_wrapper<SteamRegistration>> cursor_;
    bool pumping_ = false;
};

inline SteamRegistration::~SteamRegistration() {
    cancel();
}

inline void SteamRegistration::cancel() {
    if (!dispatch_)
        return;
    auto& dispatch = dispatch_->get();
    if (dispatch.cursor_ && std::addressof(dispatch.cursor_->get()) == this)
        dispatch.cursor_ = next_;
    if (previous_)
        previous_->get().next_ = next_;
    else
        dispatch.first_ = next_;
    if (next_)
        next_->get().previous_ = previous_;
    dispatch_.reset();
    previous_.reset();
    next_.reset();
    call_ = k_uAPICallInvalid;
}

inline void SteamRegistration::attach(SteamDispatch& dispatch, SteamAPICall_t call) {
    cancel();
    dispatch_ = std::ref(dispatch);
    call_ = call;
    next_ = dispatch.first_;
    if (next_)
        next_->get().previous_ = std::ref(*this);
    dispatch.first_ = std::ref(*this);
}

// These adapters borrow their fixed-address receiver until cancellation.
// Business handlers receive a lexical reference to a copied SDK event; only
// manual-dispatch payload acquisition and copying use native buffer pointers.
template <typename Object, typename Event>
class SteamCallback : public SteamRegistration {
public:
    using Method = std::expected<void, StarException> (Object::*)(Event&);
    SteamCallback(SteamDispatch& dispatch, Object& object, Method method)
        : SteamRegistration(Event::k_iCallback, deliver_),
          object_(object),
          method_(method) {
        static_assert(std::is_trivially_copyable_v<Event>);
        attach(dispatch);
    }
private:
    [[nodiscard]] static std::expected<void, StarException>
    deliver_(SteamRegistration& registration, Payload const& payload, HSteamPipe) {
        auto& self = static_cast<SteamCallback&>(registration);
        auto const& callback = std::get<std::reference_wrapper<CallbackMsg_t const>>(payload).get();
        if (callback.m_cubParam != sizeof(Event))
            return std::unexpected(StarException("Invalid Steam callback payload size"));
        Event event;
        std::memcpy(&event, callback.m_pubParam, sizeof(event));
        return (self.object_.get().*self.method_)(event);
    }
    std::reference_wrapper<Object> object_;
    Method method_;
};

template <typename Object, typename Event>
class SteamCallResult : public SteamRegistration {
public:
    using Method = std::expected<void, StarException> (Object::*)(Event&, bool);
    SteamCallResult(SteamDispatch& dispatch, SteamAPICall_t call, Object& object, Method method)
        : SteamRegistration(Event::k_iCallback, deliver_),
          object_(object),
          method_(method) {
        static_assert(std::is_trivially_copyable_v<Event>);
        if (call != k_uAPICallInvalid)
            attach(dispatch, call);
    }
private:
    [[nodiscard]] static std::expected<void, StarException>
    deliver_(SteamRegistration& registration, Payload const& payload, HSteamPipe pipe) {
        auto& self = static_cast<SteamCallResult&>(registration);
        auto const& completed =
            std::get<std::reference_wrapper<SteamAPICallCompleted_t const>>(payload).get();
        auto object = self.object_;
        auto method = self.method_;
        if (completed.m_cubParam != sizeof(Event))
            return std::unexpected(StarException("Invalid Steam call result payload size"));
        Event event{};
        bool failed = false;
        if (!SteamAPI_ManualDispatch_GetAPICallResult(pipe, completed.m_hAsyncCall, &event,
                                                      sizeof(event), Event::k_iCallback, &failed))
            failed = true;
        self.cancel();  // One-shot only after receiving a correctly sized completion.
        return (object.get().*method)(event, failed);
    }
    std::reference_wrapper<Object> object_;
    Method method_;
};

}  // namespace Star

export module star.steam_dispatch;

export namespace Star {
using ::Star::SteamRegistration;
using ::Star::SteamDispatch;
using ::Star::SteamCallback;
using ::Star::SteamCallResult;
}  // namespace Star
