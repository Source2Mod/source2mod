#include "core/plugins/pluginifaces.h"

#include <map>
#include <string>
#include <utility>

namespace pluginifaces
{
    void* ForPlugin(const char* pszIface, PluginId iOwner, void* pShared)
    {
        static std::map<std::pair<PluginId, std::string>, void*> s_instances;

        const auto key = std::make_pair(iOwner, std::string(pszIface));
        const auto found = s_instances.find(key);
        if (found != s_instances.end())
            return found->second;

        void* instance = Create(pszIface, iOwner);
        if (!instance)
            instance = pShared;
        s_instances.emplace(key, instance);
        return instance;
    }
}
