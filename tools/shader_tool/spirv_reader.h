#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

// A reader of the few things poligon_shader_tool needs from a SPIR-V module: names, types,
// decorations, global variables, constants, and stores of constants into a buffer. The format
// is a stream of 32-bit words: a five-word header, then instructions whose first word holds
// the word count (high 16 bits) and the opcode (low 16 bits). Only the opcodes below are read;
// everything else is skipped by its word count.
namespace shader_tool {

struct SpirvType {
    enum Kind { Other, Void, Bool, Int, Float, Vector, Matrix, Array, RuntimeArray, Struct, Pointer, Image, Sampler, SampledImage };
    Kind kind = Other;
    std::uint32_t width = 0;        // Int, Float: bits
    bool is_signed = false;         // Int
    std::uint32_t element = 0;      // Vector, Matrix (column type), Array, Pointer (pointee), SampledImage (image)
    std::uint32_t count = 0;        // Vector components, Matrix columns, Array length
    std::vector<std::uint32_t> members;  // Struct
    std::uint32_t storage_class = 0;     // Pointer
    std::uint32_t dim = 0;          // Image: 1 = 2D, 2 = 3D, 3 = Cube (SPIR-V Dim)
    bool arrayed = false;           // Image
};

struct SpirvVariable {
    std::uint32_t id = 0;
    std::uint32_t type = 0;  // a pointer type
    std::uint32_t storage_class = 0;
};

class SpirvModule {
public:
    // False when the words are not a SPIR-V module.
    bool Parse(const std::vector<std::uint8_t>& bytes, std::string& error);

    const SpirvType* Type(std::uint32_t id) const;
    std::string Name(std::uint32_t id) const;
    std::string MemberName(std::uint32_t struct_id, std::uint32_t member) const;
    // A member's Offset, MatrixStride; a type's ArrayStride; -1 when not decorated.
    std::int64_t MemberOffset(std::uint32_t struct_id, std::uint32_t member) const;
    std::int64_t MemberMatrixStride(std::uint32_t struct_id, std::uint32_t member) const;
    std::int64_t ArrayStride(std::uint32_t type_id) const;
    // A variable's Binding and DescriptorSet; -1 when not decorated.
    std::int64_t Binding(std::uint32_t id) const;
    std::int64_t DescriptorSet(std::uint32_t id) const;
    // The value of an OpConstant (or 0 for OpConstantNull); false when `id` is no such constant.
    bool ConstantValue(std::uint32_t id, std::uint32_t& value) const;

    const std::vector<SpirvVariable>& Variables() const { return variables_; }
    // Every OpStore whose pointer is an access chain into `variable` with constant indices,
    // and whose value is a constant: the last index and the stored constant's bits.
    std::map<std::uint32_t, std::uint32_t> ConstantStores(std::uint32_t variable) const;

private:
    std::map<std::uint32_t, SpirvType> types_;
    std::map<std::uint32_t, std::string> names_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::string> member_names_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> member_offsets_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> member_matrix_strides_;
    std::map<std::uint32_t, std::uint32_t> array_strides_;
    std::map<std::uint32_t, std::uint32_t> bindings_;
    std::map<std::uint32_t, std::uint32_t> sets_;
    std::map<std::uint32_t, std::uint32_t> constants_;
    std::vector<SpirvVariable> variables_;
    struct AccessChain {
        std::uint32_t base = 0;
        std::vector<std::uint32_t> indices;  // ids of the index operands
    };
    std::map<std::uint32_t, AccessChain> access_chains_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> stores_;  // pointer, value
};

} // namespace shader_tool
