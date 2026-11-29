#pragma once

#include "core/appsystem/appsystem.h"

#include <source2mod/ISource2ModVoice.h>

#include <shareddefs.h>

#include <cstdint>
#include <map>
#include <memory>

class CCommand;

namespace voice
{
    /// ISource2ModVoice: one hook on SetClientListening, each plugin's flags and
    /// overrides kept apart and combined for it.
    class VoiceManager final : public ISource2ModVoice, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Voice; }
        bool Init(char*, size_t) override { return true; }
        void Shutdown() override;
        void OnClientDisconnect(CPlayerSlot slot) override;
        void RemoveAllForPlugin(PluginId iId) override;

        void SetVoiceFlags(CPlayerSlot slot, int iFlags) override { SetVoiceFlags(PluginId(0), slot, iFlags); }
        void SetVoiceFlags(PluginId iOwner, CPlayerSlot slot, int iFlags);
        int GetVoiceFlags(CPlayerSlot slot) override;
        void SetListenOverride(CPlayerSlot receiver, CPlayerSlot sender, Source2ModListen eListen) override { SetListenOverride(PluginId(0), receiver, sender, eListen); }
        void SetListenOverride(PluginId iOwner, CPlayerSlot receiver, CPlayerSlot sender, Source2ModListen eListen);
        Source2ModListen GetListenOverride(CPlayerSlot receiver, CPlayerSlot sender) override;
        bool IsSelfMuted(CPlayerSlot receiver, CPlayerSlot sender) override;

        /// The client's "vban" command: the first 32 slots it muted itself.
        void OnClientCommand(CPlayerSlot slot, const CCommand& args);

    private:
        struct OwnerState
        {
            int flags[MAX_PLAYERS] = {};
            uint8_t listen[MAX_PLAYERS][MAX_PLAYERS] = {};
        };

        void EnsureHook();
        void Recombine();
        bool Decide(int iReceiver, int iSender, bool& bListen) const;

        std::map<PluginId, std::unique_ptr<OwnerState>> m_owners;
        // What the hook reads, once per pair per frame: every owner together.
        int m_flags[MAX_PLAYERS] = {};
        uint8_t m_listen[MAX_PLAYERS][MAX_PLAYERS] = {};
        uint32_t m_selfMutes[MAX_PLAYERS] = {};
        // The client's "VModEnable 0" (voice_modenable 0): hears nobody, whatever the flags say.
        bool m_voiceOff[MAX_PLAYERS] = {};
        Source2ModHookId m_hook = 0;
    };

    extern VoiceManager voiceManager;
}
