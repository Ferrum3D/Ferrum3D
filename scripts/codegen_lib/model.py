from __future__ import annotations

from clang import cindex
from dataclasses import dataclass
from enum import Enum, Flag
from pathlib import Path
import uuid

UUID_NAMESPACE = uuid.UUID("ba6b72ef-3286-4c71-9822-2519da4e156a")
REF_COUNTED_OBJECT_BASE_ID = uuid.UUID("b4fa5c63-69c0-4666-8a92-726f070d769b")
CLI_SUBCOMMAND_ID = uuid.UUID("0f01e827-c9d9-43f0-8969-47bf6d035b82")


@dataclass(frozen=True)
class ModuleReference:
    name: str
    # Empty for test executables, whose generated header isn't public
    include_prefix: str

    @property
    def anchor(self) -> str:
        return f"CallLinkerAnchor_{self.name}"


@dataclass(frozen=True)
class ReflectedModule(ModuleReference):
    dependencies: list[ModuleReference]


class TypeKind(Enum):
    NORMAL = 0
    BUILTIN = 1
    EXTERNAL_CLASS = 2
    ENUM = 3
    MEMBER_CLASS = 4


# Should be kept in sync with Reflection.h
class FieldFlags(Flag):
    NONE = 0
    STATIC = 1 << 0
    INSTANCE = 1 << 1
    PRIVATE = 1 << 2
    PROTECTED = 1 << 3
    PUBLIC = 1 << 4
    POINTER = 1 << 5
    TRANSIENT = 1 << 6

    def __str__(self) -> str:
        return " | ".join(["Rtti::FieldFlags::k" + (x.name or "None").capitalize() for x in self])


class FieldInfo:
    def __init__(self, name: str, attributes: list[str], codegen_attributes: dict[str, str], flags: FieldFlags,
                 enum_value=None, is_bitfield=False) -> None:
        self.name = name
        self.attributes = attributes
        self.codegen_attributes = codegen_attributes
        self.flags = flags | (FieldFlags.TRANSIENT if "SkipSerializing" in codegen_attributes else FieldFlags.NONE)
        self.enum_value = enum_value
        self.is_bitfield = is_bitfield
        # Empty unless FE_ENUMNAME sets one; tools derive readable names from the enumerator name.
        self.display_name = codegen_attributes.get("EnumName", "")

    @property
    def skip_serializing(self) -> bool:
        return "SkipSerializing" in self.codegen_attributes


class ConstructorInfo:
    def __init__(self, args: list["ReflectedType"], is_valid: bool = True) -> None:
        self.args = args
        self.is_valid = is_valid

    @staticmethod
    def create_invalid() -> ConstructorInfo:
        info = ConstructorInfo([], False)
        return info


def get_internal_type_id(qualified_name: str) -> uuid.UUID:
    return uuid.uuid5(UUID_NAMESPACE, qualified_name)


def get_module_path(type_declaration_file_path: str, project_dir: Path) -> Path:
    file_path = Path(type_declaration_file_path).relative_to(project_dir)
    for part in file_path.parents:
        if part.parent.name == "Samples":
            return project_dir / part

        if part.name == "Shaders" and (project_dir / part.parent / "CMakeLists.txt").exists():
            return project_dir / part.parent

        if part.name == "Tests" and (part.parent.name == "FerrumCore" or "Modules" in part.parts):
            return project_dir / part

        if part.name == "Public" or part.name == "Private":
            return project_dir / part.parent

    raise Exception(f"Failed to find module path for {type_declaration_file_path}")


def get_header_path(type_declaration_file_path: str, module_path: Path) -> Path:
    relative_path = Path(type_declaration_file_path).relative_to(module_path)
    if relative_path.parts[0] == "Public" or relative_path.parts[0] == "Private" or relative_path.parts[0] == "Shaders":
        return Path(*relative_path.parts[1:])
    return relative_path


class ReflectedType:
    def __init__(
        self,
        kind: TypeKind,
        need_reflect: bool,
        id: uuid.UUID,
        namespace: str,
        name: str,
        location: cindex.SourceLocation,
        attributes: list[str],
        bases: list[ReflectedType],
        fields: list[FieldInfo],
        constructors: list[ConstructorInfo],
        is_abstract: bool,
        project_dir: Path,
        direct_bases: list[ReflectedType] | None = None,
        is_serializable: bool = False,
        has_manual_serializer: bool = False,
        serialization_fields_only: bool = False,
        serialization_version: str | None = None,
        has_unreflected_members: bool = False,
    ):
        self.need_reflect = need_reflect
        self.name = name
        self.namespace = namespace
        self.qualified_name = f"{namespace}::{name}" if namespace else name

        self.internal_id = get_internal_type_id(self.qualified_name)
        self.id = id

        assert(location.file is not None)
        self.module_path = get_module_path(location.file.name, project_dir)
        self.header_path = get_header_path(location.file.name, self.module_path)
        if self.header_path.suffix != ".h":
            raise Exception(
                f"Reflected types must be declared in header files, but {self.qualified_name} is declared in {location}"
            )

        self.attributes = attributes
        self.bases = bases
        self.direct_bases = direct_bases or []
        self.fields = fields
        self.reflection_fields = [field for field in fields if not field.is_bitfield]
        self.serialization_fields = [field for field in fields if not field.skip_serializing]
        self.constructors = constructors
        self.is_builtin = kind == TypeKind.BUILTIN
        self.is_enum = kind == TypeKind.ENUM
        self.is_external = self.is_builtin or self.is_enum or kind == TypeKind.EXTERNAL_CLASS
        self.is_member = kind == TypeKind.MEMBER_CLASS
        self.is_serializable = is_serializable
        self.has_manual_serializer = has_manual_serializer
        self.serialization_fields_only = serialization_fields_only
        self.serialization_version = serialization_version
        self.has_unreflected_members = has_unreflected_members
        self.pointer_level = 0

        # if not self.is_external and not self.is_derived_from(REF_COUNTED_OBJECT_BASE_ID) and self.id != REF_COUNTED_OBJECT_BASE_ID:
        #     print(f'Warning: {self.qualified_name} is not derived from RefCountedObjectBase')


    @property
    def supports_serialization(self) -> bool:
        return self.is_serializable or self.has_manual_serializer or any(base.supports_serialization for base in self.direct_bases)


    @property
    def has_unreflected_fields(self) -> bool:
        # Field-wise copies and traversal need reflected fields that hold the whole value. Bitfields and anonymous unions are not
        # reflected, manual serializers define their own contract, and external classes reflect public fields only.
        has_bitfields = any(field.is_bitfield for field in self.fields)
        is_external_class = self.is_external and not self.is_builtin and not self.is_enum
        # Generated serialization declares the same methods; a fields-only wrapper still has a manual contract.
        has_manual_contract = self.has_manual_serializer and (not self.is_serializable or self.serialization_fields_only)
        return has_bitfields or self.has_unreflected_members or has_manual_contract or is_external_class


    @property
    def serialization_bases(self) -> list[ReflectedType]:
        return [base for base in self.direct_bases if base.supports_serialization]


    def is_derived_from(self, base_id: uuid.UUID) -> bool:
        return any(t.id == base_id for t in self.bases)
