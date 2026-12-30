// For tools/Test-Languages.ps1 only. Gives the installed OSF Settings a private folder for its values. When the test asks for
// it, closes a message of the game or else opens the settings menu. So neither the player's files nor the keyboard are touched.
#include "REX/W32/SHELL32.h"

#include <combaseapi.h>

namespace
{
    using Queue = RE::BSService::TaskQueue;

    std::wstring g_documents;  // stands in for the player's Documents folder
    HANDLE       g_pressed{ nullptr };

    struct FindFolder
    {
        static std::int32_t Modified(const REX::W32::GUID& id, std::uint32_t flags, void* token, wchar_t** path) noexcept
        {
            if (!path || std::memcmp(&id, &REX::W32::FOLDERID_Documents, sizeof(id)) != 0) {
                return Original(id, flags, token, path);
            }
            const auto size = (g_documents.size() + 1) * sizeof(wchar_t);
            *path = static_cast<wchar_t*>(::CoTaskMemAlloc(size));
            if (!*path) {
                return E_OUTOFMEMORY;
            }
            std::memcpy(*path, g_documents.c_str(), size);
            return S_OK;
        }

        static inline decltype(&Modified) Original{ nullptr };
    };

    // OSF Settings looks up its folder while the plugins load. Its log is open by then and stays where the others are.
    bool Redirect()
    {
        const std::filesystem::path game{ REX::FModule::GetExecutingModule().GetFileName() };
        std::ifstream               file{ game.parent_path() / "Data/SFSE/Plugins/SettingsProbe.txt" };
        std::string                 documents;
        if (!std::getline(file, documents) || documents.empty()) {
            REX::ERROR("[Probe] SettingsProbe.txt names no folder");
            return false;
        }
        g_documents = std::filesystem::path(documents).wstring();
        const auto settings = REX::FModule::GetLoadedModule("OSFSettings.dll");
        if (!settings.GetBaseAddress()) {
            REX::ERROR("[Probe] OSF Settings is not loaded yet");
            return false;
        }
        constexpr auto kFunction = "SHGetKnownFolderPath";
        constexpr auto kLibrary = "SHELL32.dll";
        FindFolder::Original = reinterpret_cast<decltype(FindFolder::Original)>(settings.GetImportFunctionPointer(kFunction, kLibrary));
        if (!FindFolder::Original) {
            REX::ERROR("[Probe] OSF Settings does not import {}", kFunction);
            return false;
        }
        settings.SetImportFunctionPointer(kFunction, kLibrary, reinterpret_cast<void*>(&FindFolder::Modified));
        REX::INFO("[Probe] OSF Settings uses {}", documents);
        return true;
    }

    void Press()
    {
        const RE::BSFixedString message{ "MessageBoxMenu" };
        const RE::BSFixedString settings{ "OSFSettingsMenu" };
        auto* const             ui = RE::UI::GetSingleton();
        auto* const             queue = RE::UIMessageQueue::GetSingleton();
        if (!ui || !queue) {
            return;
        }
        const bool hasMessage = ui->IsMenuOpen(message);
        if (!hasMessage && !ui->IsMenuRegistered(settings)) {
            REX::ERROR("[Probe] The menu of OSF Settings is not there");
            return;
        }
        queue->AddMessage(hasMessage ? message : settings, hasMessage ? RE::UI_MESSAGE_TYPE::kHide : RE::UI_MESSAGE_TYPE::kShow);
        REX::INFO("[Probe] {}", hasMessage ? "Closes the message" : "Opens the settings menu");
    }

    void OnTick() noexcept
    {
        auto* const queue = Queue::GetSingleton();
        if (!queue || !Queue::IsQueueEnabled() || Queue::GetDrainOwnerThreadID() == ::GetCurrentThreadId() ||
            ::WaitForSingleObject(g_pressed, 0) != WAIT_OBJECT_0) {
            return;
        }
        try {
            queue->AddTask([]() noexcept {
                if (Queue::GetDrainOwnerThreadID() == ::GetCurrentThreadId()) {
                    Press();
                }
            });
        } catch (const std::bad_alloc&) {
            REX::ERROR("[Probe] Could not reach the game thread");
        }
    }
}

SFSE_PLUGIN_PRELOAD(const SFSE::PreLoadInterface* sfse)
{
    SFSE::Init(sfse);
    return Redirect();
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    SFSE::Init(sfse);
    const auto name = std::format(L"Local\\SettingsProbe-{}", ::GetCurrentProcessId());
    g_pressed = ::CreateEventW(nullptr, FALSE, FALSE, name.c_str());
    const auto* const messaging = SFSE::GetMessagingInterface();
    return g_pressed && messaging && messaging->RegisterListener([](SFSE::MessagingInterface::Message* message) {
        if (message && message->type == SFSE::MessagingInterface::kPostPostDataLoad) {
            if (const auto* const tasks = SFSE::GetTaskInterface()) {
                tasks->AddPermanentTask(OnTick);
            }
        }
    });
}
