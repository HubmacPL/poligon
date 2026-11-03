#include "spirv_reader.h"

#include <cstring>

namespace shader_tool {

namespace {

// Opcodes and decorations of the SPIR-V specification (unified, section 3).
enum Opcode : std::uint32_t {
    kOpName = 5,
    kOpMemberName = 6,
    kOpTypeVoid = 19,
    kOpTypeBool = 20,
    kOpTypeInt = 21,
    kOpTypeFloat = 22,
    kOpTypeVector = 23,
    kOpTypeMatrix = 24,
    kOpTypeImage = 25,
    kOpTypeSampler = 26,
    kOpTypeSampledImage = 27,
    kOpTypeArray = 28,
    kOpTypeRuntimeArray = 29,
    kOpTypeStruct = 30,
    kOpTypePointer = 32,
    kOpConstant = 43,
    kOpConstantNull = 46,
    kOpVariable = 59,
    kOpStore = 62,
    kOpAccessChain = 65,
    kOpInBoundsAccessChain = 66,
    kOpDecorate = 71,
    kOpMemberDecorate = 72,
};
enum Decoration : std::uint32_t { kArrayStride = 6, kMatrixStride = 7, kBinding = 33, kDescriptorSet = 34, kOffset = 35 };

constexpr std::uint32_t kSpirvMagic = 0x07230203u;

// A literal string starting at `words[first]`: UTF-8, nul-terminated, padded to whole words.
std::string LiteralString(const std::uint32_t* words, std::uint32_t first, std::uint32_t count) {
    std::string text;
    for (std::uint32_t i = first; i < count; ++i) {
        char bytes[4];
        std::memcpy(bytes, &words[i], 4);
        for (char c : bytes) {
            if (c == '\0') {
                return text;
            }
            text.push_back(c);
        }
    }
    return text;
}

} // namespace

bool SpirvModule::Parse(const std::vector<std::uint8_t>& bytes, std::string& error) {
    if (bytes.size() < 20 || bytes.size() % 4 != 0) {
        error = "SPIR-V module of a wrong size";
        return false;
    }
    std::vector<std::uint32_t> words(bytes.size() / 4);
    std::memcpy(words.data(), bytes.data(), bytes.size());
    if (words[0] != kSpirvMagic) {
        error = "not a SPIR-V module";
        return false;
    }
    size_t position = 5;
    while (position < words.size()) {
        const std::uint32_t count = words[position] >> 16;
        const std::uint32_t opcode = words[position] & 0xffffu;
        if (count == 0 || position + count > words.size()) {
            error = "SPIR-V instruction past the end of the module";
            return false;
        }
        const std::uint32_t* w = &words[position];
        switch (opcode) {
        case kOpName:
            names_[w[1]] = LiteralString(w, 2, count);
            break;
        case kOpMemberName:
            member_names_[{w[1], w[2]}] = LiteralString(w, 3, count);
            break;
        case kOpTypeVoid:
            types_[w[1]].kind = SpirvType::Void;
            break;
        case kOpTypeBool:
            types_[w[1]].kind = SpirvType::Bool;
            break;
        case kOpTypeInt: {
            SpirvType& type = types_[w[1]];
            type.kind = SpirvType::Int;
            type.width = w[2];
            type.is_signed = w[3] != 0;
            break;
        }
        case kOpTypeFloat: {
            SpirvType& type = types_[w[1]];
            type.kind = SpirvType::Float;
            type.width = w[2];
            break;
        }
        case kOpTypeVector:
        case kOpTypeMatrix: {
            SpirvType& type = types_[w[1]];
            type.kind = opcode == kOpTypeVector ? SpirvType::Vector : SpirvType::Matrix;
            type.element = w[2];
            type.count = w[3];
            break;
        }
        case kOpTypeImage: {
            SpirvType& type = types_[w[1]];
            type.kind = SpirvType::Image;
            type.element = w[2];
            type.dim = w[3];
            type.arrayed = w[5] != 0;
            break;
        }
        case kOpTypeSampler:
            types_[w[1]].kind = SpirvType::Sampler;
            break;
        case kOpTypeSampledImage: {
            SpirvType& type = types_[w[1]];
            type.kind = SpirvType::SampledImage;
            type.element = w[2];
            break;
        }
        case kOpTypeArray: {
            SpirvType& type = types_[w[1]];
            type.kind = SpirvType::Array;
            type.element = w[2];
            std::uint32_t length = 0;
            ConstantValue(w[3], length);
            type.count = length;
            break;
        }
        case kOpTypeRuntimeArray: {
            SpirvType& type = types_[w[1]];
            type.kind = SpirvType::RuntimeArray;
            type.element = w[2];
            break;
        }
        case kOpTypeStruct: {
            SpirvType& type = types_[w[1]];
            type.kind = SpirvType::Struct;
            type.members.assign(w + 2, w + count);
            break;
        }
        case kOpTypePointer: {
            SpirvType& type = types_[w[1]];
            type.kind = SpirvType::Pointer;
            type.storage_class = w[2];
            type.element = w[3];
            break;
        }
        case kOpConstant:
            constants_[w[2]] = count > 3 ? w[3] : 0u;
            break;
        case kOpConstantNull:
            constants_[w[2]] = 0u;
            break;
        case kOpVariable:
            // Global variables only: those outside functions come before the first function,
            // but locals are harmless here (they hold no names the tool looks for).
            variables_.push_back({w[2], w[1], w[3]});
            break;
        case kOpAccessChain:
        case kOpInBoundsAccessChain: {
            AccessChain chain;
            chain.base = w[3];
            chain.indices.assign(w + 4, w + count);
            access_chains_[w[2]] = chain;
            break;
        }
        case kOpStore:
            stores_.push_back({w[1], w[2]});
            break;
        case kOpDecorate:
            if (count >= 4 && w[2] == kArrayStride) {
                array_strides_[w[1]] = w[3];
            } else if (count >= 4 && w[2] == kBinding) {
                bindings_[w[1]] = w[3];
            } else if (count >= 4 && w[2] == kDescriptorSet) {
                sets_[w[1]] = w[3];
            }
            break;
        case kOpMemberDecorate:
            if (count >= 5 && w[3] == kOffset) {
                member_offsets_[{w[1], w[2]}] = w[4];
            } else if (count >= 5 && w[3] == kMatrixStride) {
                member_matrix_strides_[{w[1], w[2]}] = w[4];
            }
            break;
        default:
            break;
        }
        position += count;
    }
    return true;
}

const SpirvType* SpirvModule::Type(std::uint32_t id) const {
    const auto found = types_.find(id);
    return found != types_.end() ? &found->second : nullptr;
}

std::string SpirvModule::Name(std::uint32_t id) const {
    const auto found = names_.find(id);
    return found != names_.end() ? found->second : std::string();
}

std::string SpirvModule::MemberName(std::uint32_t struct_id, std::uint32_t member) const {
    const auto found = member_names_.find({struct_id, member});
    return found != member_names_.end() ? found->second : std::string();
}

std::int64_t SpirvModule::MemberOffset(std::uint32_t struct_id, std::uint32_t member) const {
    const auto found = member_offsets_.find({struct_id, member});
    return found != member_offsets_.end() ? static_cast<std::int64_t>(found->second) : -1;
}

std::int64_t SpirvModule::MemberMatrixStride(std::uint32_t struct_id, std::uint32_t member) const {
    const auto found = member_matrix_strides_.find({struct_id, member});
    return found != member_matrix_strides_.end() ? static_cast<std::int64_t>(found->second) : -1;
}

std::int64_t SpirvModule::ArrayStride(std::uint32_t type_id) const {
    const auto found = array_strides_.find(type_id);
    return found != array_strides_.end() ? static_cast<std::int64_t>(found->second) : -1;
}

std::int64_t SpirvModule::Binding(std::uint32_t id) const {
    const auto found = bindings_.find(id);
    return found != bindings_.end() ? static_cast<std::int64_t>(found->second) : -1;
}

std::int64_t SpirvModule::DescriptorSet(std::uint32_t id) const {
    const auto found = sets_.find(id);
    return found != sets_.end() ? static_cast<std::int64_t>(found->second) : -1;
}

bool SpirvModule::ConstantValue(std::uint32_t id, std::uint32_t& value) const {
    const auto found = constants_.find(id);
    if (found == constants_.end()) {
        return false;
    }
    value = found->second;
    return true;
}

std::map<std::uint32_t, std::uint32_t> SpirvModule::ConstantStores(std::uint32_t variable) const {
    std::map<std::uint32_t, std::uint32_t> result;
    for (const auto& [pointer, value_id] : stores_) {
        const auto chain = access_chains_.find(pointer);
        if (chain == access_chains_.end() || chain->second.base != variable || chain->second.indices.empty()) {
            continue;
        }
        std::uint32_t index = 0;
        std::uint32_t value = 0;
        if (ConstantValue(chain->second.indices.back(), index) && ConstantValue(value_id, value)) {
            result[index] = value;
        }
    }
    return result;
}

} // namespace shader_tool
