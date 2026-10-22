#include "platform/mdns_browser.h"

#include "platform/strings.h"

#include <framebird/util/log.hpp>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windns.h>

#include <map>
#include <mutex>
#include <set>

namespace framebird::win {

struct MdnsBrowser::State {
    std::wstring service_type;
    Callback callback;

    std::mutex mutex;
    bool alive = true;
    bool browsing = false;
    std::map<std::wstring, MdnsService> services;
    std::set<std::wstring> resolving;
    DNS_SERVICE_CANCEL browse_cancel{};
};

namespace {

struct ResolveContext {
    std::shared_ptr<MdnsBrowser::State> state;
    std::wstring instance;
    DNS_SERVICE_CANCEL cancel{};
};

// DNS-SD escapes spaces and punctuation in instance names as \DDD or \c.
std::wstring unescape_label(std::wstring_view text) {
    std::wstring out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\\' && i + 3 < text.size() && iswdigit(text[i + 1]) && iswdigit(text[i + 2]) &&
            iswdigit(text[i + 3])) {
            out += static_cast<wchar_t>((text[i + 1] - L'0') * 100 + (text[i + 2] - L'0') * 10 + (text[i + 3] - L'0'));
            i += 3;
        } else if (text[i] == L'\\' && i + 1 < text.size()) {
            out += text[++i];
        } else {
            out += text[i];
        }
    }
    return out;
}

std::string display_name(const std::wstring& instance, const std::wstring& service_type) {
    const auto end = instance.find(L"." + service_type);
    return to_utf8(unescape_label(std::wstring_view(instance).substr(0, end)));
}

std::string format_address(const DNS_SERVICE_INSTANCE& instance) {
    char buffer[INET6_ADDRSTRLEN] = {};
    if (instance.ip4Address) {
        inet_ntop(AF_INET, instance.ip4Address, buffer, sizeof(buffer));
        return buffer;
    }
    if (instance.ip6Address) {
        inet_ntop(AF_INET6, instance.ip6Address, buffer, sizeof(buffer));
        return std::format("{}%{}", buffer, instance.dwInterfaceIndex);
    }
    return {};
}

// Runs the callback under the lock so the destructor can't race a late delivery.
void notify(MdnsBrowser::State& state) {
    std::scoped_lock lock(state.mutex);
    if (!state.alive) {
        return;
    }
    std::vector<MdnsService> snapshot;
    for (const auto& [_, service] : state.services) {
        snapshot.push_back(service);
    }
    state.callback(std::move(snapshot));
}

VOID WINAPI on_resolved(DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance) {
    std::unique_ptr<ResolveContext> resolve(static_cast<ResolveContext*>(context));
    auto& state = *resolve->state;

    bool changed = false;
    {
        std::scoped_lock lock(state.mutex);
        state.resolving.erase(resolve->instance);
        if (status == ERROR_SUCCESS && instance && state.alive) {
            MdnsService service;
            service.instance = to_utf8(resolve->instance);
            service.name = display_name(resolve->instance, state.service_type);
            service.host = format_address(*instance);
            service.port = instance->wPort;
            if (!service.host.empty()) {
                state.services[resolve->instance] = std::move(service);
                changed = true;
            }
        }
    }
    if (instance) {
        DnsServiceFreeInstance(instance);
    }
    if (changed) {
        notify(state);
    }
}

void resolve(const std::shared_ptr<MdnsBrowser::State>& state, const std::wstring& instance) {
    {
        std::scoped_lock lock(state->mutex);
        if (!state->alive || !state->resolving.insert(instance).second) {
            return;
        }
    }

    auto context = std::make_unique<ResolveContext>();
    context->state = state;
    context->instance = instance;

    DNS_SERVICE_RESOLVE_REQUEST request{};
    request.Version = DNS_QUERY_REQUEST_VERSION1;
    request.QueryName = context->instance.data();
    request.pResolveCompletionCallback = on_resolved;
    request.pQueryContext = context.get();

    if (DnsServiceResolve(&request, &context->cancel) == DNS_REQUEST_PENDING) {
        context.release(); // owned by on_resolved from here
    } else {
        std::scoped_lock lock(state->mutex);
        state->resolving.erase(instance);
    }
}

VOID WINAPI on_browse(DWORD status, PVOID context, PDNS_RECORD records) {
    const auto& state = *static_cast<std::shared_ptr<MdnsBrowser::State>*>(context);
    if (status != ERROR_SUCCESS || !records) {
        if (records) {
            DnsRecordListFree(records, DnsFreeRecordList);
        }
        return;
    }

    std::vector<std::wstring> to_resolve;
    bool removed = false;
    for (PDNS_RECORD record = records; record; record = record->pNext) {
        if (record->wType != DNS_TYPE_PTR || !record->Data.PTR.pNameHost) {
            continue;
        }
        std::wstring instance = record->Data.PTR.pNameHost;
        if (record->dwTtl == 0) { // goodbye packet: the service went away
            std::scoped_lock lock(state->mutex);
            removed |= state->services.erase(instance) > 0;
        } else {
            to_resolve.push_back(std::move(instance));
        }
    }
    DnsRecordListFree(records, DnsFreeRecordList);

    for (const auto& instance : to_resolve) {
        resolve(state, instance);
    }
    if (removed) {
        notify(*state);
    }
}

} // namespace

MdnsBrowser::MdnsBrowser(std::wstring service_type, Callback callback) : state_(std::make_shared<State>()) {
    state_->service_type = std::move(service_type);
    state_->callback = std::move(callback);
}

MdnsBrowser::~MdnsBrowser() {
    std::scoped_lock lock(state_->mutex);
    state_->alive = false;
    if (state_->browsing) {
        DnsServiceBrowseCancel(&state_->browse_cancel);
    }
}

bool MdnsBrowser::start() {
    // The context deliberately outlives this object: the OS may deliver one last
    // callback after cancellation, and `alive` turns that into a no-op.
    auto* context = new std::shared_ptr<State>(state_);
    const std::wstring query = state_->service_type + L".local";

    DNS_SERVICE_BROWSE_REQUEST request{};
    request.Version = DNS_QUERY_REQUEST_VERSION1;
    request.QueryName = query.c_str();
    request.pBrowseCallback = on_browse;
    request.pQueryContext = context;

    const DNS_STATUS status = DnsServiceBrowse(&request, &state_->browse_cancel);
    if (status != DNS_REQUEST_PENDING) {
        delete context;
        log_warning("mDNS browsing unavailable (status {})", status);
        return false;
    }
    std::scoped_lock lock(state_->mutex);
    state_->browsing = true;
    return true;
}

} // namespace framebird::win
