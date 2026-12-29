// The renderer hints: whether the file that lays out the settings and commands in usdcc and the lists the delegate
// gives a host agree. usdcc leaves out what it can't use without a word but in its log, and shows a setting the file does not
// name in a group "Other".
#include <pxr/base/js/json.h>
#include <pxr/base/js/value.h>
#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/array.h>
#include <pxr/imaging/hd/pluginRenderDelegateUniqueHandle.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/primDefinition.h>
#include <pxr/usd/usd/schemaRegistry.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const TfToken kRenderer("HdUsdccNprRendererPlugin");
int failures = 0;

void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

std::string textIn(const JsObject& object, const std::string& key)
{
    const auto found = object.find(key);
    return found != object.end() && found->second.IsString() ? found->second.GetString() : std::string();
}

// The texts of a list, or none where there is no such list.
std::vector<std::string> textsIn(const JsObject& object, const std::string& key)
{
    const auto found = object.find(key);
    return found != object.end() && found->second.IsArrayOf<std::string>() ? found->second.GetArrayOf<std::string>()
                                                                          : std::vector<std::string>();
}

// The values the schemas for a RenderSettings prim allow for a token.
std::vector<std::string> allowed(const TfToken& key)
{
    for (const char* schema : {"LineSettingsAPI", "LinePaperAPI", "LineMotionSettingsAPI", "LineFrameStyleAPI"})
    {
        const UsdPrimDefinition* const d =
            UsdSchemaRegistry::GetInstance().FindAppliedAPIPrimDefinition(TfToken(schema));
        VtTokenArray tokens;
        if (d && d->GetPropertyMetadata(key, SdfFieldKeys->AllowedTokens, &tokens))
            return TfToStringVector(std::vector<TfToken>(tokens.cbegin(), tokens.cend()));
    }
    return {};
}

void testGroups(const JsObject& hints, const std::map<std::string, VtValue>& listed)
{
    std::printf("-- every setting is in one group\n");
    std::set<std::string> groups, placed;
    const auto found = hints.find("groups");
    const JsArray none;
    for (const JsValue& each : found != hints.end() && found->second.IsArray() ? found->second.GetJsArray() : none)
    {
        const JsObject group = each.IsObject() ? each.GetJsObject() : JsObject();
        const std::string name = textIn(group, "name");
        check(!name.empty() && groups.insert(name).second, "group '" + name + "' has a name of its own");
        const std::vector<std::string> keys = textsIn(group, "keys");
        check(!keys.empty(), name + " has settings");
        for (const std::string& key : keys)
        {
            if (!listed.count(key))
                check(false, name + ": the delegate lists no " + key);
            if (!placed.insert(key).second)
                check(false, name + ": " + key + " is in a group already");
        }
    }
    for (const auto& [key, fallback] : listed)
        if (!placed.count(key))
            check(false, key + " is in no group: add it to src/hydra/rendererHints.json");
    check(placed.size() == listed.size(), std::to_string(placed.size()) + " of " + std::to_string(listed.size()));
}

void testSettings(const JsObject& hints, const std::map<std::string, VtValue>& listed)
{
    std::printf("-- what is said of a setting fits it\n");
    const auto found = hints.find("settings");
    const JsObject settings =
        found != hints.end() && found->second.IsObject() ? found->second.GetJsObject() : JsObject();
    for (const auto& [key, each] : settings)
        if (!listed.count(key))
            check(false, "the delegate lists no " + key);
    for (const auto& [key, fallback] : listed)
    {
        const auto own = settings.find(key);
        const JsObject setting = own != settings.end() && own->second.IsObject() ? own->second.GetJsObject() : JsObject();
        check(!textIn(setting, "label").empty() && !textIn(setting, "help").empty(), key + " has a label and a text");

        // usdcc takes no range that the default is outside of, and no choices that it is not one of.
        const bool isNumber = fallback.IsHolding<float>() || fallback.IsHolding<int>();
        const double number = VtValue::Cast<double>(fallback).GetWithDefault<double>(0.0);
        for (const char* bound : {"min", "max"})
            if (const auto limit = setting.find(bound); limit != setting.end())
            {
                const bool isLimit = isNumber && (limit->second.IsInt() || limit->second.IsReal());
                const double value = !isLimit ? 0.0 : limit->second.IsInt() ? limit->second.GetInt() : limit->second.GetReal();
                check(isLimit && (std::string(bound) == "min" ? number >= value : number <= value),
                      key + ": its default is within its " + bound);
            }
        const std::vector<std::string> choices = textsIn(setting, "choices");
        if (fallback.IsHolding<TfToken>() || !choices.empty())
        {
            const std::string text = VtValue::Cast<std::string>(fallback).GetWithDefault<std::string>();
            check(std::count(choices.begin(), choices.end(), text) == 1, key + ": its default is one of its choices");
            check(choices == allowed(TfToken(key)), key + ": its choices are those of the schema");
        }
    }
}

// A command or an argument that the delegate does not list is left out by usdcc without a word.
void testCommands(const JsObject& hints, const HdCommandDescriptors& listed)
{
    std::printf("-- what is said of a command fits it\n");
    const auto objectIn = [](const JsObject& object, const std::string& key)
    {
        const auto found = object.find(key);
        return found != object.end() && found->second.IsObject() ? found->second.GetJsObject() : JsObject();
    };
    const JsObject commands = objectIn(hints, "commands");
    check(!listed.empty() && commands.size() == listed.size(), "every command is there, and no other");
    for (const HdCommandDescriptor& command : listed)
    {
        const std::string name = command.commandName.GetString();
        const JsObject own = objectIn(commands, name);
        check(!textIn(own, "label").empty() && !textIn(own, "help").empty(), name + " has a label and a text");
        const JsObject args = objectIn(own, "args");
        check(args.size() == command.commandArgs.size(), name + ": every argument is there, and no other");
        for (const HdCommandArgDescriptor& arg : command.commandArgs)
        {
            const std::string key = arg.argName.GetString();
            const JsObject said = objectIn(args, key);
            check(!textIn(said, "label").empty(), name + ": " + key + " has a label");
            if (said.count("type"))
            {
                const std::string type = textIn(said, "type");
                check(type == "openFile" || type == "saveFile" || type == "folder", name + ": usdcc knows the type of " + key);
                check(arg.defaultValue.IsHolding<std::string>(), name + ": " + key + " is a text, as a path has to be");
            }
        }
    }
}

}  // namespace

int main()
{
    const PlugPluginPtr plugin = PlugRegistry::GetInstance().GetPluginWithName("hdUsdccNpr");
    check(bool(plugin), "the plugin is found");
    // Where usdcc looks for it in a pack.
    const std::string file = plugin ? plugin->FindPluginResource("rendererHints.json") : std::string();
    std::ifstream input(file);
    JsParseError error;
    const JsValue root = input ? JsParseStream(input, &error) : JsValue();
    check(root.IsObject(), "its hints are read: " + file + " " + error.reason);

    std::map<std::string, VtValue> listed;
    HdCommandDescriptors commands;
    {
        const HdPluginRenderDelegateUniqueHandle delegate =
            HdRendererPluginRegistry::GetInstance().CreateRenderDelegate(kRenderer);
        check(bool(delegate), "the delegate is made");
        if (delegate)
        {
            for (const HdRenderSettingDescriptor& setting : delegate->GetRenderSettingDescriptors())
                listed[setting.key.GetString()] = setting.defaultValue;
            for (const HdCommandDescriptor& command : delegate->GetCommandDescriptors())
                commands.push_back(command);
        }
    }
    check(!listed.empty(), "and lists its settings");
    if (root.IsObject())
    {
        const JsObject& hints = root.GetJsObject();
        check(textIn(hints, "renderer") == kRenderer.GetString(), "the hints are for it");
        testGroups(hints, listed);
        testSettings(hints, listed);
        testCommands(hints, commands);
    }
    std::printf("%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
