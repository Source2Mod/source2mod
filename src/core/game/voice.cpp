#include "core/game/voice.h"

#include "core/game/functions.h"
#include "core/hooks/hooks.h"
#include "core/runtime/shared.h"
#include "utils/log.h"

#include <engine2/ivengineserver2.h>
#include <khook.hpp>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <convar.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace voice
{
    VoiceManager voiceManager;

    namespace
    {
        bool ValidSlot(int nSlot)
        {
            return nSlot >= 0 && nSlot < MAX_PLAYERS;
        }
    }

    void VoiceManager::EnsureHook()
    {
        if (m_hook || !g_pEngineServer)
            return;

        // Slot and types (bool (this, CPlayerSlot, CPlayerSlot, bool)) read off the method.
        constexpr auto method = &IVEngineServer2::SetClientListening;
        ISource2ModFunction* function = functions::functionsManager.FromVirtual(PluginId(0), KHook::GetVtableIndex(method), Source2ModFunctionTypes(method));

        ISource2ModHooks& hooks = hooks::hooksManager;
        m_hook = hooks.Hook(HookPoint::Function(function), HookTarget::Instance(g_pEngineServer), [this](FunctionContext& ctx, bool)
        {
            bool listen = false;
            if (Decide(ctx.GetArg<int>(1), ctx.GetArg<int>(2), listen))
                ctx.SetArg<bool>(3, listen);
            return Action::Ignore;
        });
        if (!m_hook)
            FP_ERROR("Could not hook IVEngineServer2::SetClientListening: voice flags and overrides do nothing");
    }

    bool VoiceManager::Decide(int nReceiver, int nSender, bool& bListen) const
    {
        if (!ValidSlot(nReceiver) || !ValidSlot(nSender))
            return false;

        if (m_voiceOff[nReceiver] || (nSender < 32 && (m_selfMutes[nReceiver] & (1u << nSender))))
        {
            bListen = false;
            return true;
        }

        const int senderFlags = m_flags[nSender];
        const int receiverFlags = m_flags[nReceiver];
        if (senderFlags & Source2ModVoice_Muted)
        {
            bListen = false;
            return true;
        }

        const auto override_ = static_cast<Source2ModListen>(m_listen[nReceiver][nSender]);
        if (override_ != Source2ModListen::Default)
        {
            bListen = override_ == Source2ModListen::Hear;
            return true;
        }

        if ((senderFlags & Source2ModVoice_All) || (receiverFlags & Source2ModVoice_ListenAll))
        {
            bListen = true;
            return true;
        }

        if ((senderFlags & Source2ModVoice_Team) || (receiverFlags & Source2ModVoice_ListenTeam))
        {
            CCSPlayerController* receiverController = CCSPlayerController::FromSlot(nReceiver);
            CCSPlayerController* senderController = CCSPlayerController::FromSlot(nSender);
            if (!receiverController || !senderController)
                return false;
            bListen = receiverController->m_iTeamNum() == senderController->m_iTeamNum();
            return true;
        }

        return false;
    }

    void VoiceManager::Recombine()
    {
        std::memset(m_flags, 0, sizeof(m_flags));
        std::memset(m_listen, 0, sizeof(m_listen));
        for (const auto& [owner, state] : m_owners)
        {
            for (int receiver = 0; receiver < MAX_PLAYERS; receiver++)
            {
                m_flags[receiver] |= state->flags[receiver];
                for (int sender = 0; sender < MAX_PLAYERS; sender++)
                {
                    const uint8_t listen = state->listen[receiver][sender];
                    // A mute from any plugin wins over a hear from another.
                    if (listen == static_cast<uint8_t>(Source2ModListen::Mute) || (listen && !m_listen[receiver][sender]))
                        m_listen[receiver][sender] = listen;
                }
            }
        }
    }

    void VoiceManager::SetVoiceFlags(PluginId nOwner, CPlayerSlot slot, int nFlags)
    {
        if (!ValidSlot(slot.Get()))
            return;
        EnsureHook();

        auto& state = m_owners[nOwner];
        if (!state)
            state = std::make_unique<OwnerState>();
        state->flags[slot.Get()] = nFlags;

        int combined = 0;
        for (const auto& [id, other] : m_owners)
            combined |= other->flags[slot.Get()];
        m_flags[slot.Get()] = combined;
    }

    int VoiceManager::GetVoiceFlags(CPlayerSlot slot)
    {
        return ValidSlot(slot.Get()) ? m_flags[slot.Get()] : 0;
    }

    void VoiceManager::SetListenOverride(PluginId nOwner, CPlayerSlot receiver, CPlayerSlot sender, Source2ModListen eListen)
    {
        const int r = receiver.Get();
        const int s = sender.Get();
        if (!ValidSlot(r) || !ValidSlot(s))
            return;
        EnsureHook();

        auto& state = m_owners[nOwner];
        if (!state)
            state = std::make_unique<OwnerState>();
        state->listen[r][s] = static_cast<uint8_t>(eListen);

        uint8_t combined = 0;
        for (const auto& [id, other] : m_owners)
        {
            const uint8_t value = other->listen[r][s];
            if (value == static_cast<uint8_t>(Source2ModListen::Mute) || (value && !combined))
                combined = value;
        }
        m_listen[r][s] = combined;
    }

    Source2ModListen VoiceManager::GetListenOverride(CPlayerSlot receiver, CPlayerSlot sender)
    {
        if (!ValidSlot(receiver.Get()) || !ValidSlot(sender.Get()))
            return Source2ModListen::Default;
        return static_cast<Source2ModListen>(m_listen[receiver.Get()][sender.Get()]);
    }

    bool VoiceManager::IsSelfMuted(CPlayerSlot receiver, CPlayerSlot sender)
    {
        const int s = sender.Get();
        return ValidSlot(receiver.Get()) && s >= 0 && s < 32 && (m_selfMutes[receiver.Get()] & (1u << s));
    }

    void VoiceManager::OnClientCommand(CPlayerSlot slot, const CCommand& args)
    {
        if (!ValidSlot(slot.Get()) || args.ArgC() < 2)
            return;

        // voice_modenable 0 (the scoreboard's "incoming comms" toggle): the client plays whatever the server
        // sends it, the game stops sending by passing false to SetClientListening (CVoiceGameMgr UpdateMasks,
        // g_PlayerModEnable) -- which a plugin's All/ListenAll/Hear would turn back to true.
        if (!V_stricmp(args.Arg(0), "VModEnable"))
        {
            m_voiceOff[slot.Get()] = std::atoi(args.Arg(1)) == 0;
            return;
        }

        if (V_stricmp(args.Arg(0), "vban"))
            return;

        EnsureHook();
        unsigned int mask = 0;
        std::sscanf(args.Arg(1), "%x", &mask);
        m_selfMutes[slot.Get()] = mask;
    }

    void VoiceManager::OnClientDisconnect(CPlayerSlot slot)
    {
        const int s = slot.Get();
        if (!ValidSlot(s))
            return;

        m_selfMutes[s] = 0;
        m_voiceOff[s] = false;
        for (const auto& [owner, state] : m_owners)
        {
            state->flags[s] = 0;
            for (int other = 0; other < MAX_PLAYERS; other++)
            {
                state->listen[s][other] = 0;
                state->listen[other][s] = 0;
            }
        }
        Recombine();
    }

    void VoiceManager::RemoveAllForPlugin(PluginId nId)
    {
        if (m_owners.erase(nId))
            Recombine();
    }

    void VoiceManager::Shutdown()
    {
        if (m_hook)
            static_cast<ISource2ModHooks&>(hooks::hooksManager).Unhook(m_hook);
        m_hook = 0;
        m_owners.clear();
    }
}
