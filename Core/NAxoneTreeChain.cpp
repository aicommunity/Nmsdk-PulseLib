#include "NAxoneTreeChain.h"
#include "TimeLearner/StrictNativeJson.h"
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <stdexcept>

namespace NMSDK {
namespace {
void Need(bool condition, const std::string& reason)
{
    if(!condition) throw std::invalid_argument("NAxoneTreeChain: " + reason);
}

bool Identifier(const std::string& text)
{
    if(text.empty() || text.size() > 64) return false;
    const auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
    if(!letter(text.front())) return false;
    return std::all_of(text.begin(), text.end(), [&](char c) {
        return letter(c) || (c >= '0' && c <= '9') || c == '_';
    });
}

void Keys(const QJsonObject& object, const std::set<QString>& allowed)
{
    for(auto it = object.begin(); it != object.end(); ++it)
        Need(allowed.count(it.key()) != 0, "unknown field " + it.key().toStdString());
}

std::string Text(const QJsonObject& object, const char* name)
{
    Need(object.value(name).isString(), std::string("missing/nonstring ") + name);
    return object.value(name).toString().toStdString();
}

int Integer(const QJsonObject& object, const char* name, int low, int high)
{
    const auto value = object.value(name);
    Need(value.isDouble(), std::string("missing/nonnumeric ") + name);
    const double number = value.toDouble();
    Need(std::isfinite(number) && number == std::floor(number) && number >= low && number <= high,
         std::string("integer range ") + name);
    return static_cast<int>(number);
}

std::map<std::string, AxoneTreeSection> ById(const AxoneTreeTopology& topology)
{
    std::map<std::string, AxoneTreeSection> result;
    for(const auto& section : topology.sections) result.emplace(section.id, section);
    return result;
}

void Built(UEPtr<UContainer> node, bool initialize)
{
    const auto marker = node->OperationFailureSequence();
    node->Build();
    if(initialize && !node->IsInit()) node->Init();
    if(!node->IsReady() || (initialize && !node->IsInit()) || node->HasOperationFailureSince(marker))
        throw std::runtime_error("NAxoneTreeChain: child lifecycle failure: " + node->GetName());
}
} // namespace

AxoneTreeTopology NAxoneTreeChain::ParseTopology(const std::string& json)
{
    Need(json.size() <= 262144, "topology exceeds 256 KiB");
    const auto object = TimeLearner::ParseStrictNativeJsonObject(json, 262144);
    Keys(object, {"schema_version", "sections", "ports", "output_port"});
    Need(Integer(object, "schema_version", 1, 1) == 1, "unsupported version");
    Need(object.value("sections").isArray(), "sections must be array");
    const auto declarations = object.value("sections").toArray();
    Need(!declarations.isEmpty() && declarations.size() <= 256, "section count outside 1..256");
    std::map<std::string, AxoneTreeSection> sections;
    std::vector<std::string> declarationOrder;
    std::string root;
    int total = 0;
    for(const auto& value : declarations) {
        Need(value.isObject(), "section must be object");
        const auto row = value.toObject();
        Keys(row, {"id", "parent", "attach_segment", "carrier", "segments", "internode_delay_s"});
        AxoneTreeSection section;
        section.id = Text(row, "id");
        Need(Identifier(section.id) && section.id != "Input" && section.id != "Output" &&
             section.id != "Topology", "invalid/reserved section ID");
        section.parent = Text(row, "parent");
        section.carrier = Text(row, "carrier");
        Need(section.carrier == "NAxoneChain" || section.carrier == "NAxoneChainAndDelay",
             "unsupported section carrier");
        section.segments = Integer(row, "segments", 1, 4096);
        section.attachSegment = Integer(row, "attach_segment", 0, 4096);
        total += section.segments;
        Need(total <= 16384, "total segments exceeds 16384");
        if(section.carrier == "NAxoneChainAndDelay") {
            Need(row.value("internode_delay_s").isDouble(), "missing internode delay");
            section.internodeDelay = row.value("internode_delay_s").toDouble();
            Need(std::isfinite(section.internodeDelay) && section.internodeDelay > 0,
                 "invalid internode delay");
        } else {
            Need(!row.contains("internode_delay_s"), "internode delay does not apply to NAxoneChain");
        }
        if(section.parent.empty()) {
            Need(root.empty() && section.attachSegment == 0, "exactly one root with attach_segment=0 required");
            root = section.id;
        } else {
            Need(Identifier(section.parent) && section.parent != section.id && section.attachSegment > 0,
                 "invalid parent or attachment");
        }
        Need(sections.emplace(section.id, section).second, "duplicate section ID");
        declarationOrder.push_back(section.id);
    }
    Need(!root.empty(), "missing root");
    for(const auto& item : sections) {
        const auto& section = item.second;
        if(section.parent.empty()) continue;
        const auto parent = sections.find(section.parent);
        Need(parent != sections.end(), "missing parent " + section.parent);
        Need(section.attachSegment <= parent->second.segments, "attachment exceeds parent length");
    }
    AxoneTreeTopology result;
    std::map<std::string, int> marks;
    std::function<void(const std::string&)> visit = [&](const std::string& id) {
        Need(marks[id] != 1, "cycle");
        if(marks[id] == 2) return;
        marks[id] = 1;
        const auto& section = sections.at(id);
        if(!section.parent.empty()) visit(section.parent);
        marks[id] = 2;
        result.sections.push_back(section);
    };
    for(const auto& id : declarationOrder) visit(id);
    Need(result.sections.front().id == root, "disconnected topology");
    Need(object.value("ports").isObject(), "ports must be object");
    const auto ports = object.value("ports").toObject();
    Need(!ports.isEmpty() && ports.size() <= 256, "port count outside 1..256");
    for(auto it = ports.begin(); it != ports.end(); ++it) {
        const auto port = it.key().toStdString();
        Need(Identifier(port) && port != "Input" && port != "Output" && port != "Topology",
             "invalid/reserved port ID");
        Need(it.value().isString(), "port section must be string");
        const auto section = it.value().toString().toStdString();
        Need(sections.count(section) != 0, "port refers to missing section");
        result.ports.emplace(port, section);
    }
    result.outputPort = Text(object, "output_port");
    Need(result.ports.count(result.outputPort) != 0, "missing primary output port");
    return result;
}

void NAxoneTreeChain::ValidateExtension(const AxoneTreeTopology& previous,
                                       const AxoneTreeTopology& proposed)
{
    const auto next = ById(proposed);
    Need(previous.outputPort == proposed.outputPort, "changing initialized primary port is unsupported");
    for(const auto& before : previous.sections) {
        const auto found = next.find(before.id);
        Need(found != next.end(), "removing initialized sections is unsupported");
        const auto& after = found->second;
        Need(before.parent == after.parent && before.attachSegment == after.attachSegment &&
             before.carrier == after.carrier && before.internodeDelay == after.internodeDelay,
             "reparenting/carrier/default-delay changes require a detached replacement");
        Need(after.segments >= before.segments, "shortening initialized sections is unsupported");
    }
    for(const auto& port : previous.ports) {
        const auto found = proposed.ports.find(port.first);
        Need(found != proposed.ports.end() && found->second == port.second,
             "removing/rebinding initialized ports is unsupported");
    }
}

NAxoneTreeChain::NAxoneTreeChain() : Topology("Topology", this, &NAxoneTreeChain::SetTopology) {}

NAxoneTreeChain* NAxoneTreeChain::New(void) { return new NAxoneTreeChain; }

bool NAxoneTreeChain::Build(void)
{
    // UItem::Disconnect/Free calls virtual Build. During release the native
    // graph is deliberately becoming incomplete; rebuilding it would recreate
    // links/children whose owners, environment or logger have been detached.
    if(releasing) return true;
    return NAxoneCommon::Build();
}

void NAxoneTreeChain::Free(void)
{
    if(releasing) throw std::runtime_error("NAxoneTreeChain: recursive Free");
    AdvanceIdentityObservation();
    attachmentEditing=false;restoringAttachment=false;
    releasing = true;
    struct Guard { bool* value; ~Guard() { if(value) *value = false; } } guard{&releasing};
    // Disconnect the complete graph before any source section is returned to
    // storage. Aliases must not outlive the native properties they resolve to.
    BreakLinks();
    ClearPropertyAliases();
    active = AxoneTreeTopology{};
    // A non-storage Free may delete this object. Only pooled instances may
    // reset their process-local guard after the native Free returns.
    if(!GetStorage()) guard.value = nullptr;
    NAxoneCommon::Free();
}

bool NAxoneTreeChain::CheckComponentType(UEPtr<UContainer> component) const
{
    return bool(dynamic_pointer_cast<NAxoneChain>(component)) ||
           bool(dynamic_pointer_cast<NAxoneChainAndDelay>(component));
}

bool NAxoneTreeChain::SetTopology(const std::string& value)
{
    const auto proposed = ParseTopology(value);
    if(IsInit() && !Topology.GetData().empty() && !restoringAttachment)
        ValidateExtension(ParseTopology(Topology.GetData()), proposed);
    Ready = false;
    return true;
}

void NAxoneTreeChain::RollbackAttachmentTopology(const std::string& expected,const std::string& previous)
{
    Need(attachmentEditing && !building && !releasing && Topology.GetData()==expected,"invalid attachment rollback boundary");
    const auto before=ParseTopology(previous),after=ParseTopology(expected);ValidateExtension(before,after);
    const auto old=ById(before),now=ById(after);
    for(const auto& section:before.sections)Need(now.at(section.id).segments==section.segments,"rollback may not shorten existing sections");
    {
        releasing=true;restoringAttachment=true;
        struct Guard { bool& first;bool& second;~Guard(){first=false;second=false;} } guard{releasing,restoringAttachment};
        active=before;
        for(const auto& port:after.ports)if(before.ports.count(port.first)==0)DelPropertyAlias(port.first);
        for(auto it=after.sections.rbegin();it!=after.sections.rend();++it)if(!old.count(it->id)){
            const auto component=GetComponent(it->id,true);if(component)DelComponent(it->id);
        }
        Topology=previous;
    }
    const auto marker=OperationFailureSequence();Need(Build() && IsReady() && !HasOperationFailureSince(marker),"attachment rollback build failed");
    if(!IsInit())Init();Need(IsInit() && IsReady() && !HasOperationFailureSince(marker),"attachment rollback initialization failed");
}

bool NAxoneTreeChain::ADefault(void)
{
    // Explicit factory reset may discard an old graph; Build/Reset may not.
    UnInit();
    while(GetNumComponents() > 0) DelComponent(GetComponentByIndex(0)->GetName());
    ClearPropertyAliases();
    active = AxoneTreeTopology{};
    Topology = R"({"schema_version":1,"sections":[{"id":"Root","parent":"","attach_segment":0,"carrier":"NAxoneChain","segments":1}],"ports":{"main":"Root"},"output_port":"main"})";
    return NAxoneCommon::ADefault();
}

bool NAxoneTreeChain::ABuild(void)
{
    if(building) throw std::runtime_error("NAxoneTreeChain: recursive Build");
    building = true;
    struct Guard { bool& value; ~Guard() { value = false; } } guard{building};
    const auto proposed = ParseTopology(Topology.GetData());
    const auto declarations = ById(proposed);
    // Validate cold replacements first. Initialized sections must keep their
    // identities; an uninitialized native copy may contain a factory graph.
    std::vector<std::string> coldReplacements;
    for(int index = 0; index < GetNumComponents(); ++index) {
        auto child = GetComponentByIndex(index);
        const auto found = declarations.find(child->GetName());
        bool compatible = found != declarations.end();
        if(compatible) {
            const auto& carrier = found->second.carrier;
            compatible = (carrier == "NAxoneChain" && bool(dynamic_pointer_cast<NAxoneChain>(child))) ||
                         (carrier == "NAxoneChainAndDelay" && bool(dynamic_pointer_cast<NAxoneChainAndDelay>(child)));
        }
        Need(compatible || !IsInit(), "initialized child class/identity mismatch");
        if(!compatible) coldReplacements.push_back(child->GetName());
    }
    for(const auto& name : coldReplacements) DelComponent(name);
    for(const auto& section : proposed.sections) {
        auto child = GetComponent(section.id, true);
        if(section.carrier == "NAxoneChain") {
            auto chain = dynamic_pointer_cast<NAxoneChain>(child);
            if(!chain) chain = AddMissingComponent<NAxoneChain>(section.id, "NAxoneChain");
            Need(bool(chain), "section factory failure");
            chain->NumSegments = section.segments;
            Built(chain, IsInit());
        } else {
            auto chain = dynamic_pointer_cast<NAxoneChainAndDelay>(child);
            const bool existing = bool(chain);
            if(!chain) chain = AddMissingComponent<NAxoneChainAndDelay>(section.id, "NAxoneChainAndDelay");
            Need(bool(chain), "section factory failure");
            chain->NumNodes = section.segments;
            if(!existing) chain->InternodeDelayTime = section.internodeDelay;
            Built(chain, IsInit());
        }
    }
    for(const auto& section : proposed.sections) {
        if(section.parent.empty()) continue;
        const auto from = section.parent + ".Segment" + std::to_string(section.attachSegment);
        Need(CreateLink(from, "Output", section.id, "Input"), "failed branch attachment");
    }
    // Only aliases are installed, no relays or extra simulation ticks.
    for(const auto& port : active.ports)
        if(proposed.ports.count(port.first) == 0) DelPropertyAlias(port.first);
    for(const auto& port : proposed.ports) {
        DelPropertyAlias(port.first);
        Need(AddPropertyAlias(port.first, port.second, "Output", ptOutput | ptPubState), "failed port alias");
    }
    active = proposed;
    return true;
}

void NAxoneTreeChain::UpdateComputationOrder(void)
{
    int position = 0;
    for(const auto& section : active.sections)
        Need(SetComponentPosition(section.id, position++), "failed topological ordering");
}

UEPtr<NAxoneCommon> NAxoneTreeChain::GetPortComponent(const std::string& port) const
{
    Need(IsReady(), "ports require a successfully built graph");
    const auto found = active.ports.find(port);
    Need(found != active.ports.end(), "unknown port " + port);
    auto component = dynamic_pointer_cast<NAxoneCommon>(GetComponent(found->second, true));
    Need(bool(component), "port section is not built");
    return component;
}

std::string NAxoneTreeChain::ResolvePortPath(const std::string& port) const
{
    return GetPortComponent(port)->GetName() + ".Output";
}

bool NAxoneTreeChain::AReset(void)
{
    // UStorage::ReturnObject sets Activity=false after children and ownership
    // are released; UContainer::SetActivity calls Reset. No topology remains
    // to reorder at that point, but the scalar source state can still reset.
    if(releasing) return NAxoneCommon::AReset();
    // Native serialization owns the graph and learned child parameters.
    active = ParseTopology(Topology.GetData());
    UpdateComputationOrder();
    return NAxoneCommon::AReset();
}

void NAxoneTreeChain::Init(void)
{
    if(!GetActivity()) return;
    // Build before UContainer::Init visits children: the configured graph
    // may differ from the storage image and new sections need native Init.
    if(!IsReady()) Build();
    if(!IsReady()) return;
    NAxoneCommon::Init();
}

bool NAxoneTreeChain::Calculate(void)
{
    if(!IsInit()) return NAxoneCommon::Calculate();
    if(!IsReady()) {
        const auto marker = OperationFailureSequence();
        Build();
        if(!IsReady() || HasOperationFailureSince(marker))
            throw std::runtime_error("NAxoneTreeChain: calculation on invalid graph");
    }
    Need(!active.sections.empty(), "missing built topology");
    auto entry = dynamic_pointer_cast<NAxoneCommon>(GetComponent(active.sections.front().id, true));
    Need(bool(entry), "missing root section");
    *entry->Input = *Input;
    return NAxoneCommon::Calculate(); // Native scheduler calculates every child once.
}

bool NAxoneTreeChain::ACalculate(void)
{
    auto terminal = GetPortComponent(active.outputPort);
    *Output = *terminal->Output;
    return true;
}

} // namespace NMSDK
