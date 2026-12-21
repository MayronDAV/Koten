#include "ktnpch.h"
#include "ScriptGlue.h"
#include "ScriptEngine.h"
#include "Koten/OS/KeyCodes.h"
#include "Koten/OS/MouseCodes.h"
#include "Koten/OS/Input.h"
#include "Koten/OS/GamepadCodes.h"
#include "Koten/Project/Project.h"
#include "Koten/Scene/SceneManager.h"
#include "Koten/Systems/B2Physics.h"
#include "Koten/Asset/PrefabImporter.h"
#include "Koten/Core/Application.h"

// lib
#include <mono/metadata/object.h>
#include <mono/metadata/reflection.h>
#include <mono/metadata/appdomain.h>
#include <box2d/box2d.h>

// std
#include <vector>
#include <iterator>
#include <cmath>



namespace KTN
{
    struct ScriptGlueData
    {
        Unique<WindowService> Window;

        std::unordered_map<MonoType*, std::function<bool(Entity)>> EntityHasComponentFuncs;

        std::unordered_map<uint64_t, RenderCommand> CommandsCache;
    };
    static ScriptGlueData* s_ScriptGlueData = nullptr;

    namespace
    {
        struct SceneHandle
        {
            uint64_t Handle;

            // Configuration Data

            uint8_t UsePhysics2D;
        };

        struct RenderListHandle
        {
            uint64_t SceneHandle;
            uint32_t ID;
        };


        static std::string MonoStringToString(MonoString* p_String)
        {
            KTN_PROFILE_FUNCTION_LOW();

            char* cStr = mono_string_to_utf8(p_String);
            std::string str(cStr);
            mono_free(cStr);
            return str;
        }

        static B2BodyID GetPhysicsBody2D(Entity p_Entity)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (p_Entity.HasComponent<Rigidbody2DComponent>())
                return p_Entity.GetComponent<Rigidbody2DComponent>().Body;
            else if (p_Entity.HasComponent<CharacterBody2DComponent>())
                return p_Entity.GetComponent<CharacterBody2DComponent>().Body;
            else if (p_Entity.HasComponent<StaticBody2DComponent>())
                return p_Entity.GetComponent<StaticBody2DComponent>().Body;

            return {};
        }

        static Entity FindWithUUID(ObjectHandle p_Handle)
        {
            if (!p_Handle.SceneHandle)
                return SceneManager::GetEntityByUUID(p_Handle.ID);

            auto scene = SceneManager::GetScene(p_Handle.SceneHandle);
            return scene->GetEntityByUUID(p_Handle.ID);
        }

        static std::filesystem::path GetFileSystemPath(const std::string& p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            std::filesystem::path filepath = FileSystem::NormalizePath(p_Path);
            if (filepath.is_absolute())
                return filepath;

            if (Project::GetActive() && !Project::GetActive()->IsRuntime())
                filepath = (Project::GetProjectDirectory() / p_Path).lexically_normal();

            return filepath;
        }

        #define KTN_ADD_INTERNAL_CALL(Name) mono_add_internal_call("KTN.InternalCalls::" #Name, Name)

        static MonoObject* GetScriptInstance(UUID p_UUID)
        {
            return ScriptEngine::GetManagedInstance(p_UUID);
        }

        #pragma region Renderer

        static RenderList& GetCustomRenderList(RenderListHandle p_Handle)
        {
            static RenderList empty = {};
            empty = {};

            auto scene = SceneManager::GetScene(p_Handle.SceneHandle);
            if (!scene)
            {
                KTN_CORE_ERROR("Invalid Scene Handle: {}", p_Handle.SceneHandle);
                return empty;
            }

            auto& lists = scene->GetCustomRenderLists();
            auto it = lists.find(p_Handle.ID);
            if (it == lists.end())
            {
                KTN_CORE_ERROR("Invalid RenderList ID: {}", p_Handle.ID);
                return empty;
            }

            return it->second.List;
        }

        static uint32_t Renderer_CreateRenderList(AssetHandle p_SceneHandle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!scene)
            {
                KTN_CORE_ERROR("Invalid Scene Handle: {}", (uint64_t)p_SceneHandle);
                return UINT32_MAX;
            }

            return scene->CreateCustomRenderList();
        }

        static bool Renderer_DestroyList(RenderListHandle p_RenderList)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (!p_RenderList.SceneHandle || !p_RenderList.ID)
                return false;

            auto scene = SceneManager::GetScene(p_RenderList.SceneHandle);
            if (!scene)
            {
                KTN_CORE_ERROR("Invalid Scene Handle: {}", p_RenderList.SceneHandle);
                return false;
            }

            scene->DestroyCustomRenderList(p_RenderList.ID);
            return true;
        }

        static bool Renderer_SubmitObjectImpl(RenderListHandle p_RenderList, ObjectHandle p_Handle, glm::vec3* p_Position, glm::vec3* p_Scale, glm::vec3* p_Rotation, uint64_t p_WorldBodyID = INVALID_B2_ID)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (!s_ScriptGlueData)
                return false;

            //KTN_CORE_WARN("Calling Renderer_SubmitObject - RenderList ({}, {}), Handle({}, {}, {})",
            //    p_RenderList.SceneHandle, p_RenderList.ID, p_Handle.ID, p_Handle.SceneHandle, p_Handle.Type);

            auto scene = SceneManager::GetScene(p_RenderList.SceneHandle);
            if (!scene)
            {
                KTN_CORE_ERROR("Invalid Scene Handle: {}", p_RenderList.SceneHandle);
                return false;
            }

            auto& lists = scene->GetCustomRenderLists();
            auto it     = lists.find(p_RenderList.ID);
            if (it == lists.end())
            {
                KTN_CORE_ERROR("Invalid RenderList ID: {}", p_RenderList.ID);
                return false;
            }

            auto& list = it->second.List;
            auto type  = (AssetType)p_Handle.Type;
            auto submitCommand = [&](RenderCommand p_Command)
            {
                if (p_WorldBodyID != INVALID_B2_ID)
                {
                    auto* physics = scene->GetSystemManager()->HasSystem<B2Physics>() ? scene->GetSystemManager()->GetSystem<B2Physics>() : nullptr;
                    glm::mat4 bodyTransform(1.0f);
                    glm::vec2 bodyShapeSize(1.0f);
                    if (!physics || !physics->GetWorldBodyTransform(p_WorldBodyID, bodyTransform) ||
                        !physics->GetWorldBodyShapeSize(p_WorldBodyID, bodyShapeSize))
                    {
                        KTN_CORE_ERROR("Invalid WorldBody '{}' for render command.", p_WorldBodyID);
                        return false;
                    }

                    p_Command.WorldBodyID          = p_WorldBodyID;
                    p_Command.BodyLocalTransform   = p_Command.Transform;
                    p_Command.BodyInitialShapeSize = bodyShapeSize;
                    p_Command.Transform            = bodyTransform * p_Command.BodyLocalTransform;
                    p_Command.Bounds               = std::monostate{};
                }
                list.Submit(p_Command);
                return true;
            };

            auto cacheIt = s_ScriptGlueData->CommandsCache.find(p_Handle.ID);
            if (cacheIt != s_ScriptGlueData->CommandsCache.end())
            {
                RenderCommand command = cacheIt->second;

                TransformComponent transform = {};
                transform.SetLocalTranslation(p_Position ? *p_Position : glm::vec3{ 0.0f });
                transform.SetLocalScale(      p_Scale    ? *p_Scale    : glm::vec3{ 1.0f });
                transform.SetLocalRotation(   p_Rotation ? *p_Rotation : glm::vec3{ 0.0f });
                transform.SetWorldMatrix({ 1.0f });

                command.ID        = INVALID_PICKING_ID;
                command.Changed   = true;
                command.Transform = transform.GetWorldMatrix();
                if (auto* value = std::get_if<Math::BoundingBox>(&command.Bounds))
                    value->Transform(command.Transform);

                return submitCommand(std::move(command));
            }

            if (type == AssetType::None)
            {
                auto entity = scene->GetEntityByUUID(p_Handle.ID);
                if (!entity)
                {
                    KTN_CORE_ERROR("Failed to submit the object. Please provide a valid game object id! ID: {}", p_Handle.ID);
                    return false;
                }

                if (!entity.HasComponent<TransformComponent>())
                    return false;

                auto transform = entity.GetComponent<TransformComponent>();
                transform.SetLocalTranslation(p_Position ? *p_Position : glm::vec3{ 0.0f });
                transform.SetLocalScale(      p_Scale    ? *p_Scale    : glm::vec3{ 1.0f });
                transform.SetLocalRotation(   p_Rotation ? *p_Rotation : glm::vec3{ 0.0f });
                transform.SetWorldMatrix({ 1.0f });

                RenderCommand command = {};
                command.ID            = INVALID_PICKING_ID;
                command.Transform     = transform.GetWorldMatrix();
                command.Changed       = true;

                if (Scene::ProccessEntityRenderCommand(command, entity))
                {
                    if (!submitCommand(command))
                        return false;
                    RenderCommand cachedCommand = command;
                    cachedCommand.Transform = glm::mat4(1.0f);
                    if (Scene::ProccessEntityRenderCommand(cachedCommand, entity))
                        s_ScriptGlueData->CommandsCache[p_Handle.ID] = std::move(cachedCommand);
                }
            }

            if (type == AssetType::Prefab)
            {
                auto assetManager        = AssetManager::Get();
                if (!assetManager || !assetManager->IsAssetHandleValid(p_Handle.ID))
                {
                    KTN_CORE_ERROR("Failed to submit prefab. Please provide a valid prefab handle! Handle: {}", p_Handle.ID);
                    return false;
                }

                const auto& metadata     = assetManager->GetMetadata(p_Handle.ID);
                auto sourceScene         = CreateRef<Scene>();
                Ref<Prefab> prefab       = nullptr;

                if (auto project         = Project::GetActive();
                    project && project->IsRuntime())
                {
                    const Buffer* buffer = assetManager->GetAssetBuffer(p_Handle.ID);
                    if (buffer)
                        prefab           = PrefabImporter::LoadBin(*buffer, sourceScene);
                }
                else
                {
                    prefab               = PrefabImporter::Load(sourceScene, metadata.FilePath);
                }

                if (!prefab || !prefab->Entt)
                {
                    KTN_CORE_ERROR("Failed to load prefab data for render submission. Handle: {}", p_Handle.ID);
                    return false;
                }

                auto& entt = prefab->Entt;
                if (!entt.HasComponent<RuntimeComponent>() || !entt.HasComponent<TransformComponent>() ||
                    !entt.GetComponent<RuntimeComponent>().Active)
                    return false;

                auto transform = entt.GetComponent<TransformComponent>();
                transform.SetLocalTranslation(p_Position ? *p_Position : glm::vec3{ 0.0f });
                transform.SetLocalScale(      p_Scale ? *p_Scale : glm::vec3{ 1.0f });
                transform.SetLocalRotation(   p_Rotation ? *p_Rotation : glm::vec3{ 0.0f });
                transform.SetWorldMatrix({ 1.0f });

                RenderCommand command = {};
                command.ID            = INVALID_PICKING_ID;
                command.Transform     = transform.GetWorldMatrix();
                command.Changed       = true;

                if (!Scene::ProccessEntityRenderCommand(command, entt))
                    return false;

                if (!submitCommand(command))
                    return false;

                RenderCommand cachedCommand = command;
                cachedCommand.Transform = glm::mat4(1.0f);
                if (Scene::ProccessEntityRenderCommand(cachedCommand, entt))
                    s_ScriptGlueData->CommandsCache[p_Handle.ID] = std::move(cachedCommand);

                return true;
            }

            return false;
        }

        static bool Renderer_SubmitObject(RenderListHandle p_RenderList, ObjectHandle p_Handle, glm::vec3* p_Position, glm::vec3* p_Scale, glm::vec3* p_Rotation)
        {
            return Renderer_SubmitObjectImpl(p_RenderList, p_Handle, p_Position, p_Scale, p_Rotation);
        }

        static bool Renderer_SubmitObjectWithWorldBody(RenderListHandle p_RenderList, ObjectHandle p_Handle, glm::vec3* p_Position, glm::vec3* p_Scale, glm::vec3* p_Rotation, uint64_t p_WorldBodyID)
        {
            if (p_WorldBodyID == INVALID_B2_ID)
                return false;
            return Renderer_SubmitObjectImpl(p_RenderList, p_Handle, p_Position, p_Scale, p_Rotation, p_WorldBodyID);
        }

        #pragma endregion

        #pragma region FileSystem

        static bool FileSystem_Exists(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            std::error_code error;
            bool exists = std::filesystem::exists(filePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_Exists error {} - {}: {}", error.category().name(), error.value(), error.message());
            }

            return !error && exists;
        }

        static bool FileSystem_WriteFile(MonoString* p_Path, MonoString* p_Text)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            const std::string nativeText = MonoStringToString(p_Text);

            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            if (filePath.has_parent_path())
            {
                std::error_code error;
                std::filesystem::create_directories(filePath.parent_path(), error);
                if (error)
                {
                    KTN_CORE_ERROR("FileSystem_WriteFile error {} - {}: {}", error.category().name(), error.value(), error.message());
                    return false;
                }
            }

            return FileSystem::WriteTextFile(filePath.generic_string(), nativeText);
        }

        static MonoString* FileSystem_ReadFile(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);

            std::error_code error;
            const bool exists = std::filesystem::exists(filePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_ReadFile error {} - {}: {}", error.category().name(), error.value(), error.message());
            }

            if (error || !exists)
                return nullptr;

            std::string text = FileSystem::ReadFile(filePath.string());
            return ScriptEngine::CreateString(text.c_str());
        }

        static bool FileSystem_WriteFileBinary(MonoString* p_Path, MonoArray* p_Data)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (!p_Data)
                return false;

            const std::string nativePath   = MonoStringToString(p_Path);
            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            if (filePath.has_parent_path())
            {
                std::error_code error;
                std::filesystem::create_directories(filePath.parent_path(), error);
                if (error)
                {
                    KTN_CORE_ERROR("FileSystem_WriteFileBinary error {} - {}: {}", error.category().name(), error.value(), error.message());
                    return false;
                }
            }

            const uintptr_t length  = mono_array_length(p_Data);
            Buffer bytes(length);

            if (!bytes.Data || length <= 0 || length >= UINT64_MAX)
                return false;

            for (uintptr_t i = 0; i < length; ++i)
            {
                const uint8_t value = mono_array_get(p_Data, uint8_t, i);
                bytes.Data[i]       = value;
            }

            return FileSystem::WriteFile(filePath.string(), bytes.Data, bytes.Size);;
        }

        static MonoArray* FileSystem_ReadFileBinary(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath    = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);

            std::error_code error;
            const bool exists = std::filesystem::exists(filePath, error);
            if (!exists)
                return nullptr;

            if (error)
            {
                KTN_CORE_ERROR("FileSystem_ReadFileBinary error {} - {}: {}", error.category().name(), error.value(), error.message());
                return nullptr;
            }

            auto buffer = FileSystem::ReadFileBinary(filePath.string());
            if (!buffer.Data || buffer.Size <= 0)
                return nullptr;

            MonoArray* result = mono_array_new(ScriptEngine::GetAppDomain(), mono_get_byte_class(), buffer.Size);
            if (!result)
                return nullptr;

            for (size_t i = 0; i < buffer.Size; ++i)
                mono_array_set(result, uint8_t, i, buffer.Data[i]);

            return result;
        }

        static bool FileSystem_CreateDirectories(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);

            std::error_code error;
            const bool created = std::filesystem::create_directories(filePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_CreateDirectories error {} - {}: {}", error.category().name(), error.value(), error.message());
            }

            return !error && created;
        }

        static bool FileSystem_Copy(MonoString* p_Source, MonoString* p_Destination)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativeSource = MonoStringToString(p_Source);
            const std::string nativeDestination = MonoStringToString(p_Destination);

            if (nativeSource.empty() || nativeDestination.empty())
                return false;

            std::filesystem::path src = GetFileSystemPath(nativeSource);
            std::filesystem::path dest = GetFileSystemPath(nativeDestination);

            std::error_code error;
            if (!std::filesystem::exists(src, error))
            {
                KTN_CORE_ERROR("FileSystem_Copy error: Source file does not exist: {}", src.string());
                return false;
            }

            if (dest.has_parent_path())
            {
                std::filesystem::create_directories(dest.parent_path(), error);
                if (error)
                {
                    KTN_CORE_ERROR("FileSystem_Copy error {} - {}: {}", error.category().name(), error.value(), error.message());
                }
            }

            const bool copied = std::filesystem::copy_file(src, dest, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_Copy error {} - {}: {}", error.category().name(), error.value(), error.message());
            }

            return !error && copied;
        }

        static bool FileSystem_Move(MonoString* p_Source, MonoString* p_Destination)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativeSource      = MonoStringToString(p_Source);
            const std::string nativeDestination = MonoStringToString(p_Destination);

            if (nativeSource.empty() || nativeDestination.empty())
                return false;

            std::filesystem::path src  = GetFileSystemPath(nativeSource);
            std::filesystem::path dest = GetFileSystemPath(nativeDestination);

            std::error_code error;
            if (!std::filesystem::exists(src, error))
            {
                KTN_CORE_ERROR("FileSystem_Move error: Source file does not exist: {}", src.string());
                return false;
            }

            if (dest.has_parent_path())
            {
                std::filesystem::create_directories(dest.parent_path(), error);
                if (error)
                {
                    KTN_CORE_ERROR("FileSystem_Move error {} - {}: {}", error.category().name(), error.value(), error.message());
                    return false;
                }
            }

            std::filesystem::rename(src, dest, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_Move error {} - {}: {}", error.category().name(), error.value(), error.message());
            }

            return !error;
        }

        static void FileSystem_Rename(MonoString* p_Path, MonoString* p_NewName)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath    = MonoStringToString(p_Path);
            const std::string nativeNewName = MonoStringToString(p_NewName);

            if (nativePath.empty() || nativeNewName.empty())
                return;

            std::filesystem::path filePath    = GetFileSystemPath(nativePath);
            std::filesystem::path newFilePath = filePath.parent_path() / nativeNewName;

            std::error_code error;
            std::filesystem::rename(filePath, newFilePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_Rename error {} - {}: {}", error.category().name(), error.value(), error.message());
            }
        }

        static bool FileSystem_Remove(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath   = MonoStringToString(p_Path);
            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);

            std::error_code error;
            const bool removed = std::filesystem::remove(filePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_Remove error {} - {}: {}", error.category().name(), error.value(), error.message());
            }

            return !error && removed;
        }

        static MonoString* FileSystem_GetName(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            if (!filePath.has_filename())
                return nullptr;

            std::string name = filePath.filename().generic_string();
            return ScriptEngine::CreateString(name.c_str());
        }

        static MonoString* FileSystem_GetStem(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            if (!filePath.has_stem())
                return nullptr;

            std::string name = filePath.stem().generic_string();
            return ScriptEngine::CreateString(name.c_str());
        }

        static MonoString* FileSystem_GetExtension(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            if (!filePath.has_extension())
                return nullptr;

            std::string name = filePath.extension().generic_string();
            return ScriptEngine::CreateString(name.c_str());
        }

        static MonoString* FileSystem_GetParent(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            if (!filePath.has_parent_path())
                return nullptr;

            std::string name = filePath.parent_path().lexically_normal().generic_string();
            return ScriptEngine::CreateString(name.c_str());
        }

        static MonoString* FileSystem_GetAbsolute(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);

            std::error_code error;
            auto path = std::filesystem::absolute(filePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_GetAbsolute error {} - {}: {}", error.category().name(), error.value(), error.message());
                return nullptr;
            }

            std::string newPath = path.lexically_normal().generic_string();
            return ScriptEngine::CreateString(newPath.c_str());
        }

        static MonoString* FileSystem_GetRelative(MonoString* p_Path, MonoString* p_BasePath)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath     = MonoStringToString(p_Path);
            const std::string nativeBasePath = MonoStringToString(p_BasePath);
            if (nativePath.empty() || nativeBasePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            std::filesystem::path basePath = GetFileSystemPath(nativeBasePath);

            std::error_code error;
            auto newFilepath = std::filesystem::relative(filePath, basePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_GetRelative error {} - {}: {}", error.category().name(), error.value(), error.message());
                return nullptr;
            }

            std::string newPath = newFilepath.lexically_normal().generic_string();
            return ScriptEngine::CreateString(newPath.c_str());
        }

        static MonoString* FileSystem_ReplaceExtension(MonoString* p_Path, MonoString* p_Extension)
        {
            KTN_PROFILE_FUNCTION_LOW();
            const std::string nativePath      = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            const std::string nativeExtension = MonoStringToString(p_Extension);
            std::filesystem::path filePath    = GetFileSystemPath(nativePath);

            std::string newPath = filePath.replace_extension(nativeExtension).lexically_normal().generic_string();
            return ScriptEngine::CreateString(newPath.c_str());
        }

        static MonoString* FileSystem_Normalize(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath   = MonoStringToString(p_Path);
            if (nativePath.empty())
                return nullptr;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);

            std::string newPath            = filePath.lexically_normal().generic_string();
            return ScriptEngine::CreateString(newPath.c_str());
        }

        static bool FileSystem_IsAbsolute(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            return filePath.is_absolute();
        }

        static bool FileSystem_IsRelative(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);
            return filePath.is_relative();
        }

        static bool FileSystem_IsDirectory(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);

            std::error_code error;
            bool isDir = std::filesystem::is_directory(filePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_IsDirectory error {} - {}: {}", error.category().name(), error.value(), error.message());
            }

            return !error && isDir;
        }

        static bool FileSystem_IsRegularFile(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            const std::string nativePath = MonoStringToString(p_Path);
            if (nativePath.empty())
                return false;

            std::filesystem::path filePath = GetFileSystemPath(nativePath);

            std::error_code error;
            bool isFile = std::filesystem::is_regular_file(filePath, error);
            if (error)
            {
                KTN_CORE_ERROR("FileSystem_IsRegularFile error {} - {}: {}", error.category().name(), error.value(), error.message());
            }

            return !error && isFile;
        }

        #pragma endregion
        
        #pragma region Window

        static void Window_SetTitle(MonoString* p_Title)
        {
            KTN_PROFILE_FUNCTION_LOW();

            std::string title = MonoStringToString(p_Title);
            s_ScriptGlueData->Window->SetTitle(title);
        }

        static void Window_SetVsync(bool p_Value)
        {
            KTN_PROFILE_FUNCTION_LOW();

            s_ScriptGlueData->Window->SetVsync(p_Value);
        }

        static bool Window_IsVsync()
        {
            KTN_PROFILE_FUNCTION_LOW();

            return s_ScriptGlueData->Window->IsVsync();
        }

        static bool Window_IsMaximized()
        {
            KTN_PROFILE_FUNCTION_LOW();

            return s_ScriptGlueData->Window->IsMaximized();
        }

        static bool Window_IsMinimized()
        {
            KTN_PROFILE_FUNCTION_LOW();

            return s_ScriptGlueData->Window->IsMinimized();
        }

        static uint32_t Window_GetWidth()
        {
            KTN_PROFILE_FUNCTION_LOW();

            return s_ScriptGlueData->Window->GetWidth();
        }

        static uint32_t Window_GetHeight()
        {
            KTN_PROFILE_FUNCTION_LOW();

            return s_ScriptGlueData->Window->GetHeight();
        }

        static void Window_SetWidth(uint32_t p_Width)
        {
            KTN_PROFILE_FUNCTION_LOW();

            s_ScriptGlueData->Window->SetWidth(p_Width);
        }

        static void Window_SetHeight(uint32_t p_Height)
        {
            KTN_PROFILE_FUNCTION_LOW();

            s_ScriptGlueData->Window->SetHeight(p_Height);
        }

        static void Window_Resize(uint32_t p_Width, uint32_t p_Height)
        {
            KTN_PROFILE_FUNCTION_LOW();

            s_ScriptGlueData->Window->Resize(p_Width, p_Height);
        }

        static void Window_Close()
        {
            KTN_PROFILE_FUNCTION_LOW();

            // Sending the window closing operation to the main thread to make sure the window closes properly without causing any issues in the app.
            Application::Get().SubmitToMainThread([&]() {
                s_ScriptGlueData->Window->Close();
            });
        }

        #pragma endregion

        #pragma region Object

        static ObjectHandle Object_Instantiate(ObjectHandle p_Handle, glm::vec3* p_Position, glm::vec3* p_Scale, glm::vec3* p_Rotation)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto type = (AssetType)p_Handle.Type;

            uint64_t sceneHandle = p_Handle.SceneHandle;
            if (!sceneHandle && (type == AssetType::None || type == AssetType::Prefab))
            {
                KTN_CORE_WARN("The Scene handle '{}' is invalid, trying to get the first Scene handle!",
                    p_Handle.SceneHandle);

                auto& scenes = SceneManager::GetActiveScenes();
                if (scenes.empty())
                {
                    KTN_CORE_ERROR("Failed to instantiate the object. Please provide a valid scene handle! Handle: (ID: {}, SceneHandle: {}, Type: {})",
                        p_Handle.ID, sceneHandle, p_Handle.Type);
                    return { 0, 0, 0 };
                }

                sceneHandle = scenes[0]->Handle;
            }

            if (type == AssetType::None)
            {
                auto scene = SceneManager::GetScene(sceneHandle);
                if (!scene)
                {
                    KTN_CORE_ERROR("Failed to instantiate the object. Please provide a valid Scene Handle! Handle: (ID: {}, SceneHandle: {}, Type: {})",
                        p_Handle.ID, sceneHandle, p_Handle.Type);
                    return { 0, 0, 0 };
                }

                auto entity = scene->GetEntityByUUID(p_Handle.ID);
                if (!entity)
                {
                    KTN_CORE_ERROR("Failed to instantiate the object. Please provide a valid game object id! Handle: (ID: {}, SceneHandle: {}, Type: {})",
                        p_Handle.ID, sceneHandle, p_Handle.Type);
                    return { 0, 0, 0 };
                }

                auto newEntity = Scene::DuplicateEntity(entity);
                if (!newEntity)
                {
                    KTN_CORE_ERROR("Failed to instantiate the object. Duplicate failed! Handle: (ID: {}, SceneHandle: {}, Type: {})",
                        p_Handle.ID, sceneHandle, p_Handle.Type);
                    return { 0, 0, 0 };
                }

                auto pos   = p_Position ? *p_Position : glm::vec3{0.0f};
                auto scale = p_Scale ? *p_Scale : glm::vec3{1.0f};
                auto rot   = p_Rotation ? *p_Rotation : glm::vec3{ 0.0f };

                scene->SetEntityTransform(newEntity, pos, scale, rot);

                return { newEntity.GetUUID(), sceneHandle, 0 };
            }

            if (type == AssetType::Prefab)
            {
                auto& metadata = AssetManager::Get()->GetMetadata(p_Handle.ID);
                delete metadata.AssetData;
                metadata.AssetData = nullptr;
                metadata.AssetData = new PrefabContext{ 0, (AssetHandle)sceneHandle };

                auto prefab = AssetManager::Get()->LoadAsset<Prefab>(p_Handle.ID, metadata);
                if (!prefab)
                {
                    KTN_CORE_ERROR("Failed to instantiate the object. Please provide a valid prefab handle! Handle: (ID: {}, SceneHandle: {}, Type: {})", 
                        p_Handle.ID, sceneHandle, p_Handle.Type);
                    return { 0, 0, 0 };
                }

                auto& entt = prefab->Entt;
                auto scene = entt.GetScene();

                auto pos   = p_Position ? *p_Position : glm::vec3{ 0.0f };
                auto scale = p_Scale ? *p_Scale : glm::vec3{ 1.0f };
                auto rot   = p_Rotation ? *p_Rotation : glm::vec3{ 0.0f };

                if (auto tcomp = entt.TryGetComponent<TransformComponent>())
                {
                    tcomp->SetLocalTranslation(pos);
                    tcomp->SetLocalScale(scale);
                    tcomp->SetLocalRotation(rot);
                }

                if (scene->GetSystemManager()->HasSystem<B2Physics>())
                {
                    auto system = scene->GetSystemManager()->GetSystem<B2Physics>();
                    if (system->IsRunning())
                    {
                        system->OnCreateEntity(entt);
                    }
                }

                if (entt.HasComponent<ScriptComponent>())
                {
                    ScriptEngine::OnCreateEntity(entt);
                }

                if (auto hcomp = entt.TryGetComponent<HierarchyComponent>())
                {
                    auto& registry = entt.GetScene()->GetRegistry();
                    entt::entity child = hcomp->First;
                    while (child != entt::null && registry.valid(child))
                    {
                        auto* ch = registry.try_get<HierarchyComponent>(child);
                        if (auto* sc = registry.try_get<ScriptComponent>(child))
                        {
                            ScriptEngine::OnCreateEntity({ child, scene });
                        }
                        child = ch ? ch->Next : entt::null;
                    }
                }

                return { entt.GetUUID(), sceneHandle, 0 };
            }

            // Load the asset
            auto& metadata = AssetManager::Get()->GetMetadata(p_Handle.ID);
            auto asset     = AssetManager::Get()->LoadAsset<Asset>(p_Handle.ID, metadata);

            return p_Handle;
        }
        
        static void Object_Destroy(ObjectHandle p_Handle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto type = (AssetType)p_Handle.Type;

            if (type == AssetType::None)
            {
                auto entt = FindWithUUID(p_Handle);
                if (!entt)
                {
                    KTN_CORE_ERROR("Failed to destroy the object. Please provide a valid uuid! Handle: (ID: {}, SceneHandle: {}, Type: {})",
                        p_Handle.ID, p_Handle.SceneHandle, p_Handle.Type);
                    return;
                }

                entt.Destroy();
            }

            if (AssetManager::Get()->IsAssetHandleValid(p_Handle.ID))
            {
                AssetManager::Get()->RemoveAsset(p_Handle.ID);
            }
        }

        #pragma endregion

        #pragma region AssetManager
        static ObjectHandle AssetManager_FindWithPath(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto path = MonoStringToString(p_Path);
            auto handle = AssetManager::Get()->GetHandleByPath(GetFileSystemPath(path).generic_string());
            auto type = AssetManager::Get()->GetAssetType(handle);
            return { handle, 0, (int32_t)type };
        }

        static bool AssetManager_IsAssetHandleValid(AssetHandle p_Handle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            return AssetManager::Get()->IsAssetHandleValid(p_Handle);
        }

        static bool AssetManager_IsAssetLoaded(AssetHandle p_Handle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            return AssetManager::Get()->IsAssetLoaded(p_Handle);
        }

        #pragma endregion

        #pragma region Time
        static float Time_GetTime()
        {
            return (float)Time::GetTime();
        }

        static float Time_GetDeltaTime()
        {
            return (float)Time::GetDeltaTime();
        }
        #pragma endregion

        #pragma region GameObject
        static bool GameObject_HasComponent(ObjectHandle p_Handle, MonoReflectionType* p_ComponentType)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Handle);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Entity UUID!");
                return false;
            }

            MonoType* managedType = mono_reflection_type_get_type(p_ComponentType);
            if (s_ScriptGlueData->EntityHasComponentFuncs.find(managedType) != s_ScriptGlueData->EntityHasComponentFuncs.end())
                return s_ScriptGlueData->EntityHasComponentFuncs.at(managedType)(entity);

            return false;
        }

        static ObjectHandle GameObject_FindWithTag(MonoString* p_Tag)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto tag = MonoStringToString(p_Tag);
            Entity entity = SceneManager::GetEntityByTag(tag);
            if (!entity)
                return { 0, 0 };

            return { entity.GetUUID(), entity.GetScene()->Handle, 0 };
        }

        static ObjectHandle GameObject_FindWithUUID(UUID p_ID)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = SceneManager::GetEntityByUUID(p_ID);
            if (!entity)
                return { 0, 0 };

            return { entity.GetUUID(), entity.GetScene()->Handle, 0 };
        }

        static bool GameObject_IsValid(ObjectHandle p_Handle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Handle);
            return entity ? true : false;
        }
        #pragma endregion

        #pragma region SceneManager
        static int SceneManager_GetConfigLoadMode()
        {
            KTN_PROFILE_FUNCTION_LOW();

            return (int)SceneManager::GetConfig().Mode;
        }

        static void SceneManager_SetConfigLoadMode(int p_LoadMode)
        {
            KTN_PROFILE_FUNCTION_LOW();

            SceneManager::GetConfig().Mode = (LoadMode)p_LoadMode;
        }

        static bool SceneManager_IsActive(AssetHandle p_SceneHandle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            return SceneManager::IsActive(p_SceneHandle);
        }

        static bool SceneManager_IsImported(AssetHandle p_SceneHandle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            return SceneManager::IsLoaded(p_SceneHandle);
        }

        static SceneHandle ReturnSceneHandle(AssetHandle p_Handle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (!p_Handle)
            {
                return { 0, 0 };
            }

            SceneConfig config = {0};
            bool isLoaded = SceneManager::IsLoaded(p_Handle);
            if (isLoaded)
            {
                auto scene = SceneManager::GetLoadedScene(p_Handle);
                if (scene)
                    config = scene->GetConfig();
                else
                {
                    KTN_CORE_ERROR("Scene is nullptr for loaded scene handle: {}", (uint64_t)p_Handle);
                }
            }

            return { p_Handle, config.UsePhysics2D };
        }

        static SceneHandle SceneManager_ImportScene(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto str = MonoStringToString(p_Path);
            auto handle = SceneManager::Import(GetFileSystemPath(str).generic_string(), true);

            return ReturnSceneHandle(handle);
        }

        static SceneHandle SceneManager_ImportSceneAsync(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto str = MonoStringToString(p_Path);
            auto handle = SceneManager::ImportAsync(GetFileSystemPath(str).generic_string());

            return ReturnSceneHandle(handle);
        }

        static SceneHandle SceneManager_LoadSceneByPath(MonoString* p_Path, int p_Mode)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto str = MonoStringToString(p_Path);
            auto handle = AssetManager::Get()->GetHandleByPath(GetFileSystemPath(str).generic_string());

            if (!SceneManager::Load(handle, (LoadMode)p_Mode, true))
            {
                return ReturnSceneHandle(0);
            }

            return ReturnSceneHandle(handle);
        }

        static SceneHandle SceneManager_LoadScene(AssetHandle p_SceneHandle, int p_Mode)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (!SceneManager::Load(p_SceneHandle, (LoadMode)p_Mode, true))
            {
                return ReturnSceneHandle(0);
            }

            return ReturnSceneHandle(p_SceneHandle);
        }

        static SceneHandle SceneManager_LoadSceneAsyncByPath(MonoString* p_Path, int p_Mode)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto str = MonoStringToString(p_Path);
            auto handle = AssetManager::Get()->GetHandleByPath(GetFileSystemPath(str).generic_string());

            SceneManager::LoadAsync(handle, (LoadMode)p_Mode);

            return ReturnSceneHandle(handle);
        }

        static SceneHandle SceneManager_LoadSceneAsync(AssetHandle p_SceneHandle, int p_Mode)
        {
            KTN_PROFILE_FUNCTION_LOW();

            SceneManager::LoadAsync(p_SceneHandle, (LoadMode)p_Mode);

            return ReturnSceneHandle(p_SceneHandle);
        }

        static void SceneManager_UnloadSceneByPath(MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto str = MonoStringToString(p_Path);
            auto handle = AssetManager::Get()->GetHandleByPath(GetFileSystemPath(str).generic_string());
            SceneManager::Unload(handle, true);
        }

        static void SceneManager_UnloadScene(AssetHandle p_SceneHandle)
        {
            KTN_PROFILE_FUNCTION_LOW();

            SceneManager::Unload(p_SceneHandle, true);
        }

        static void SceneManager_Pause(bool p_Value)
        {
            KTN_PROFILE_FUNCTION_LOW();

            SceneManager::Pause(p_Value);
        }

        static bool SceneManager_IsPaused()
        {
            KTN_PROFILE_FUNCTION_LOW();

            return SceneManager::IsPaused();
        }

        #pragma endregion

        #pragma region Scene

        static void Scene_Pause(AssetHandle p_Handle, bool p_Value)
        {
            auto scene = AssetManager::Get()->GetAsset<Scene>(p_Handle);
            KTN_CORE_VERIFY(scene, "Scene is nullptr!");

            scene->SetIsPaused(p_Value);
        }

        static bool Scene_IsPaused(AssetHandle p_Handle)
        {
            auto scene = AssetManager::Get()->GetAsset<Scene>(p_Handle);
            KTN_CORE_VERIFY(scene, "Scene is nullptr!");

            return scene->IsPaused();
        }

        static bool Scene_IsUUIDValid(AssetHandle p_Handle, UUID p_EntityID)
        {
            auto scene = AssetManager::Get()->GetAsset<Scene>(p_Handle);
            KTN_CORE_VERIFY(scene, "Scene is nullptr!");

            if (p_EntityID == 0) return false;

            auto entt = scene->GetEntityByUUID(p_EntityID);

            return entt ? true : false;
        }

        static UUID Scene_FindWithTag(AssetHandle p_Handle, MonoString* p_Tag)
        {
            auto scene = AssetManager::Get()->GetAsset<Scene>(p_Handle);
            KTN_CORE_VERIFY(scene, "Scene is nullptr!");

            auto str = MonoStringToString(p_Tag);
            auto entt = scene->GetEntityByTag(str);

            return entt ? entt.GetUUID() : UUID(0);
        }

        #pragma endregion

        #pragma region TagComponent
        static MonoString* TagComponent_GetTag(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            auto& tc = entity.GetComponent<TagComponent>();
            return ScriptEngine::CreateString(tc.Tag.c_str());
        }

        static void TagComponent_SetTag(ObjectHandle p_Obj, MonoString* p_Tag)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            auto tag = MonoStringToString(p_Tag);
            auto& tc = entity.GetComponent<TagComponent>();
            tc.Tag = tag;
        }
        #pragma endregion

        #pragma region TransformComponent
        static void TransformComponent_GetLocalTranslation(ObjectHandle p_Obj, glm::vec3* p_Result)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TransformComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TransformComponent!");
                return;
            }

            *p_Result = entity.GetComponent<TransformComponent>().GetLocalTranslation();
        }

        static void TransformComponent_SetLocalTranslation(ObjectHandle p_Obj, glm::vec3* p_Value)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);
            
            if (!entity.HasComponent<TransformComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TransformComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TransformComponent>();
            tc.SetLocalTranslation(*p_Value);
        }
        #pragma endregion

        #pragma region RuntimeComponent
        static bool RuntimeComponent_IsEnabled(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            return entity.GetComponent<RuntimeComponent>().Enabled;
        }

        static bool RuntimeComponent_IsActive(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            return entity.GetComponent<RuntimeComponent>().Active;
        }

        static void RuntimeComponent_SetEnabled(ObjectHandle p_Obj, bool p_Value)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            auto& rc = entity.GetComponent<RuntimeComponent>();
            rc.Enabled = p_Value;
        }

        static void RuntimeComponent_SetActive(ObjectHandle p_Obj, bool p_Value)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            auto& rc = entity.GetComponent<RuntimeComponent>();
            rc.Active = p_Value;
        }
        #pragma endregion

        #pragma region TextRendererComponent
        static MonoString* TextRendererComponent_GetString(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return nullptr;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            return ScriptEngine::CreateString(tc.String.c_str());
        }

        static void TextRendererComponent_SetString(ObjectHandle p_Obj, MonoString* p_String)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            tc.String = MonoStringToString(p_String);
        }

        static void TextRendererComponent_SetFont(ObjectHandle p_Obj, MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();

            std::string fontPath = MonoStringToString(p_Path);
            if (fontPath.empty())
                tc.Font = DFFont::GetDefault();
            else
            {
                fontPath = Project::GetAssetFileSystemPath(fontPath).generic_string();
                tc.Font  = AssetManager::Get()->GetHandleByPath(fontPath);
                KTN_CORE_VERIFY(tc.Font != 0, "Failed to load font from path: " + fontPath + ", Try importing the font first!");
            }
        }

        static MonoString* TextRendererComponent_GetFontPath(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return nullptr;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            return ScriptEngine::CreateString(AssetManager::Get()->GetMetadata(tc.Font).FilePath.c_str());
        }

        static MonoString* TextRendererComponent_GetFontName(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return nullptr;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            return ScriptEngine::CreateString(FileSystem::GetStem(AssetManager::Get()->GetMetadata(tc.Font).FilePath).c_str());
        }

        static void TextRendererComponent_GetColor(ObjectHandle p_Obj, glm::vec4* p_Color)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            *p_Color = tc.Color;
        }

        static void TextRendererComponent_SetColor(ObjectHandle p_Obj, glm::vec4* p_Color)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            tc.Color = *p_Color;
        }

        static void TextRendererComponent_GetBgColor(ObjectHandle p_Obj, glm::vec4* p_Color)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            *p_Color = tc.BgColor;
        }

        static void TextRendererComponent_SetBgColor(ObjectHandle p_Obj, glm::vec4* p_Color)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            tc.BgColor = *p_Color;
        }

        static void TextRendererComponent_GetCharBgColor(ObjectHandle p_Obj, glm::vec4* p_Color)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            *p_Color = tc.CharBgColor;
        }

        static void TextRendererComponent_SetCharBgColor(ObjectHandle p_Obj, glm::vec4* p_Color)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            tc.CharBgColor = *p_Color;
        }

        static bool TextRendererComponent_GetDrawBg(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return false;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            return tc.DrawBg;
        }

        static void TextRendererComponent_SetDrawBg(ObjectHandle p_Obj, bool p_Enable)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            tc.DrawBg = p_Enable;
        }

        static float TextRendererComponent_GetKerning(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return 0.0f;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            return tc.Kerning;
        }

        static void TextRendererComponent_SetKerning(ObjectHandle p_Obj, float p_Kerning)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            tc.Kerning = p_Kerning;
        }

        static float TextRendererComponent_GetLineSpacing(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return 0.0f;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            return tc.LineSpacing;
        }

        static void TextRendererComponent_SetLineSpacing(ObjectHandle p_Obj, float p_LineSpacing)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<TextRendererComponent>())
            {
                KTN_CORE_ERROR("Entity does not have TextRendererComponent!");
                return;
            }

            auto& tc = entity.GetComponent<TextRendererComponent>();
            tc.LineSpacing = p_LineSpacing;
        }
        #pragma endregion

        #pragma region Input
        static bool Input_IsKeyPressed(KeyCode p_Keycode)
        {
            return Input::IsKeyPressed(p_Keycode);
        }

        static bool Input_IsKeyJustReleased(KeyCode p_Keycode)
        {
            return Input::IsKeyJustReleased(p_Keycode);
        }

        static bool Input_IsKeyJustPressed(KeyCode p_Keycode)
        {
            return Input::IsKeyJustPressed(p_Keycode);
        }

        static bool Input_IsKeyJustHeld(KeyCode p_Keycode)
        {
            return Input::IsKeyJustHeld(p_Keycode);
        }

        static bool Input_IsMouseButtonPressed(MouseCode p_MouseCode)
        {
            return Input::IsMouseButtonPressed(p_MouseCode);
        }

        static bool Input_IsMouseButtonReleased(MouseCode p_MouseCode)
        {
            return Input::IsMouseButtonReleased(p_MouseCode);
        }

        static bool Input_IsControllerButtonPressed(int p_ControllerIndex, GamepadCode p_Button)
        {
            return Input::IsControllerButtonPressed(p_ControllerIndex, p_Button);
        }

        static bool Input_IsControllerButtonReleased(int p_ControllerIndex, GamepadCode p_Button)
        {
            return Input::IsControllerButtonReleased(p_ControllerIndex, p_Button);
        }

        static bool Input_IsControllerButtonHeld(int p_ControllerIndex, GamepadCode p_Button)
        {
            return Input::IsControllerButtonHeld(p_ControllerIndex, p_Button);
        }

        static bool Input_IsControllerConnected(int p_ControllerIndex)
        {
            return Input::IsControllerPresent(p_ControllerIndex);
        }

        static float Input_GetControllerAxis(int p_ControllerIndex, GamepadAxisCode p_Axis)
        {
            return Input::GetControllerAxis(p_ControllerIndex, p_Axis);
        }

        static float Input_GetMouseX()
        {
            return Input::GetCursorX();
        }

        static float Input_GetMouseY()
        {
            return Input::GetCursorY();
        }

        static void Input_GetMousePosition(glm::vec2* p_Result)
        {
            *p_Result = Input::GetCursorPosition();
        }

        static void Input_GetConnectedControllerIDs(MonoArray* p_Out, MonoException** p_Exception)
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto data = Input::GetConnectedControllerIDs();
            for (size_t i = 0; i < data.size(); ++i) 
            {
                mono_array_set(p_Out, int, (int)i, data[i]);
            }
        }

        static MonoString* Input_GetControllerName(int p_ControllerIndex)
        {
            KTN_PROFILE_FUNCTION_LOW();
            KTN_CORE_ASSERT(Input::IsControllerPresent(p_ControllerIndex), "Controller is not connected!");

            std::string name = Input::GetController(p_ControllerIndex)->Name;
            return ScriptEngine::CreateString(name.c_str());
        }
        #pragma endregion

        #pragma region Box2D

        static uint64_t B2_CreateStaticBox(uint64_t p_SceneHandle, glm::vec2* p_Position, glm::vec2* p_Size, float p_RotationRadians, bool p_IsTrigger)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (!p_Position || !p_Size || !std::isfinite(p_Position->x) || !std::isfinite(p_Position->y) ||
                !std::isfinite(p_Size->x) || !std::isfinite(p_Size->y) || !std::isfinite(p_RotationRadians) ||
                p_Size->x <= 0.0f || p_Size->y <= 0.0f)
            {
                KTN_CORE_ERROR("Static box position, rotation, and size must be finite, and size must be greater than zero.");
                return INVALID_B2_ID;
            }

            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
            {
                KTN_CORE_ERROR("Cannot create a static body: the scene has no B2Physics system.");
                return INVALID_B2_ID;
            }

            auto* physics = scene->GetSystemManager()->GetSystem<B2Physics>();
            Math::Transform transform({ p_Position->x, p_Position->y, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, p_RotationRadians });

            WorldBody2D body = {};
            body.Material     = PhysicsMaterial2D::GetDefault();
            body.Shape        = Math::BoundingBox({ -p_Size->x * 0.5f, -p_Size->y * 0.5f, 0.0f }, { p_Size->x * 0.5f,  p_Size->y * 0.5f, 0.0f });
            body.IsTrigger    = p_IsTrigger;

            return physics->CreateWorldBody(transform, body);
        }

        static uint64_t B2_CreateStaticCircle(uint64_t p_SceneHandle, glm::vec2* p_Position, float p_Radius, bool p_IsTrigger)
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (!p_Position || !std::isfinite(p_Position->x) || !std::isfinite(p_Position->y) ||
                !std::isfinite(p_Radius) || p_Radius <= 0.0f)
            {
                KTN_CORE_ERROR("Static circle position and radius must be finite, and radius must be greater than zero.");
                return INVALID_B2_ID;
            }

            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
            {
                KTN_CORE_ERROR("Cannot create a static body: the scene has no B2Physics system.");
                return INVALID_B2_ID;
            }

            auto* physics    = scene->GetSystemManager()->GetSystem<B2Physics>();
            Math::Transform transform({ p_Position->x, p_Position->y, 0.0f });

            WorldBody2D body = {};
            body.Material     = PhysicsMaterial2D::GetDefault();
            body.Shape        = Math::BoundingSphere({ 0.0f, 0.0f, 0.0f }, p_Radius);
            body.IsTrigger    = p_IsTrigger;

            return physics->CreateWorldBody(transform, body);
        }

        static uint64_t B2_CreateRigidbodyBox(uint64_t p_SceneHandle, glm::vec2* p_Position, glm::vec2* p_Size, float p_RotationRadians, float p_Mass, float p_GravityScale, bool p_FixedRotation, bool p_IsTrigger)
        {
            if (!p_Position || !p_Size || !std::isfinite(p_Position->x) || !std::isfinite(p_Position->y) ||
                !std::isfinite(p_Size->x) || !std::isfinite(p_Size->y) || !std::isfinite(p_RotationRadians) ||
                !std::isfinite(p_Mass) || !std::isfinite(p_GravityScale) || p_Size->x <= 0.0f || p_Size->y <= 0.0f || p_Mass <= 0.0f)
            {
                KTN_CORE_ERROR("Rigidbody box values must be finite, and size and mass must be greater than zero.");
                return INVALID_B2_ID;
            }

            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
            {
                KTN_CORE_ERROR("Cannot create a rigidbody: the scene has no B2Physics system.");
                return INVALID_B2_ID;
            }

            Math::Transform transform({ p_Position->x, p_Position->y, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, p_RotationRadians });
            WorldBody2D body = {};
            body.BodyType = WorldBody2D::Type::Rigidbody;
            body.Mass = p_Mass;
            body.Material = PhysicsMaterial2D::GetDefault();
            body.Shape = Math::BoundingBox({ -p_Size->x * 0.5f, -p_Size->y * 0.5f, 0.0f }, { p_Size->x * 0.5f, p_Size->y * 0.5f, 0.0f });
            body.IsTrigger = p_IsTrigger;
            body.Rigidbody.GravityScale = p_GravityScale;
            body.Rigidbody.FixedRotation = p_FixedRotation;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->CreateWorldBody(transform, body);
        }

        static uint64_t B2_CreateRigidbodyCircle(uint64_t p_SceneHandle, glm::vec2* p_Position, float p_Radius, float p_Mass, float p_GravityScale, bool p_FixedRotation, bool p_IsTrigger)
        {
            if (!p_Position || !std::isfinite(p_Position->x) || !std::isfinite(p_Position->y) ||
                !std::isfinite(p_Radius) || !std::isfinite(p_Mass) || !std::isfinite(p_GravityScale) || p_Radius <= 0.0f || p_Mass <= 0.0f)
            {
                KTN_CORE_ERROR("Rigidbody circle values must be finite, and radius and mass must be greater than zero.");
                return INVALID_B2_ID;
            }

            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
            {
                KTN_CORE_ERROR("Cannot create a rigidbody: the scene has no B2Physics system.");
                return INVALID_B2_ID;
            }

            Math::Transform transform({ p_Position->x, p_Position->y, 0.0f });
            WorldBody2D body = {};
            body.BodyType = WorldBody2D::Type::Rigidbody;
            body.Mass = p_Mass;
            body.Material = PhysicsMaterial2D::GetDefault();
            body.Shape = Math::BoundingSphere({ 0.0f, 0.0f, 0.0f }, p_Radius);
            body.IsTrigger = p_IsTrigger;
            body.Rigidbody.GravityScale = p_GravityScale;
            body.Rigidbody.FixedRotation = p_FixedRotation;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->CreateWorldBody(transform, body);
        }

        static bool B2_GetWorldBodyPosition(uint64_t p_SceneHandle, uint64_t p_ID, glm::vec2* p_Position)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!p_Position || !scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->GetWorldBodyPosition(p_ID, *p_Position);
        }

        static bool B2_SetWorldBodyPosition(uint64_t p_SceneHandle, uint64_t p_ID, glm::vec2* p_Position)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!p_Position || !scene || !std::isfinite(p_Position->x) || !std::isfinite(p_Position->y) || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->SetWorldBodyPosition(p_ID, *p_Position);
        }

        static bool B2_GetWorldBodyRotation(uint64_t p_SceneHandle, uint64_t p_ID, float* p_Rotation)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!p_Rotation || !scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->GetWorldBodyRotation(p_ID, *p_Rotation);
        }

        static bool B2_SetWorldBodyRotation(uint64_t p_SceneHandle, uint64_t p_ID, float p_Rotation)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!scene || !std::isfinite(p_Rotation) || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->SetWorldBodyRotation(p_ID, p_Rotation);
        }

        static bool B2_GetWorldBodyLinearVelocity(uint64_t p_SceneHandle, uint64_t p_ID, glm::vec2* p_Velocity)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!p_Velocity || !scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->GetWorldBodyLinearVelocity(p_ID, *p_Velocity);
        }

        static bool B2_SetWorldBodyLinearVelocity(uint64_t p_SceneHandle, uint64_t p_ID, glm::vec2* p_Velocity)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!p_Velocity || !scene || !std::isfinite(p_Velocity->x) || !std::isfinite(p_Velocity->y) || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->SetWorldBodyLinearVelocity(p_ID, *p_Velocity);
        }

        static bool B2_GetWorldBodyShapeSize(uint64_t p_SceneHandle, uint64_t p_ID, glm::vec2* p_Size)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!p_Size || !scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->GetWorldBodyShapeSize(p_ID, *p_Size);
        }

        static bool B2_SetWorldBodyBoxSize(uint64_t p_SceneHandle, uint64_t p_ID, glm::vec2* p_Size)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!p_Size || !scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->SetWorldBodyBoxSize(p_ID, *p_Size);
        }

        static bool B2_SetWorldBodyCircleRadius(uint64_t p_SceneHandle, uint64_t p_ID, float p_Radius)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->SetWorldBodyCircleRadius(p_ID, p_Radius);
        }

        static bool B2_DestroyWorldBody(uint64_t p_SceneHandle, uint64_t p_ID)
        {
            auto scene = SceneManager::GetScene(p_SceneHandle);
            if (!scene || !scene->GetSystemManager()->HasSystem<B2Physics>())
                return false;
            return scene->GetSystemManager()->GetSystem<B2Physics>()->DestroyWorldBody(p_ID);
        }

        static void B2_GetLinearVelocity(ObjectHandle p_Obj, glm::vec2* p_OutVelocity)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;

            B2BodyID body = GetPhysicsBody2D(entity);
            if (body.Index == -1)
            {
                KTN_CORE_ERROR("Entity does not have a physics body!");
                return;
            }

            b2BodyId bodyId = { body.Index, body.World, body.Generation };
            auto velocity = b2Body_GetLinearVelocity(bodyId);
            p_OutVelocity->x = velocity.x;
            p_OutVelocity->y = velocity.y;
        }

        static void B2_SetLinearVelocity(ObjectHandle p_Obj, glm::vec2* p_Velocity)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;


            B2BodyID body = GetPhysicsBody2D(entity);
            if (body.Index == -1)
            {
                KTN_CORE_ERROR("Entity does not have a physics body!");
                return;
            }

            b2BodyId bodyId = { body.Index, body.World, body.Generation };
            b2Body_SetLinearVelocity(bodyId, { p_Velocity->x, p_Velocity->y });
        }

        static float B2_GetAngularVelocity(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return 0.0f;

            B2BodyID body = GetPhysicsBody2D(entity);
            if (body.Index == -1)
            {
                KTN_CORE_ERROR("Entity does not have a physics body!");
                return 0.0f;
            }

            b2BodyId bodyId = { body.Index, body.World, body.Generation };
            return b2Body_GetAngularVelocity(bodyId);
        }

        static void B2_SetAngularVelocity(ObjectHandle p_Obj, float p_AngVelocity)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;

            B2BodyID body = GetPhysicsBody2D(entity);
            if (body.Index == -1)
            {
                KTN_CORE_ERROR("Entity does not have a physics body!");
                return;
            }

            b2BodyId bodyId = { body.Index, body.World, body.Generation };
            b2Body_SetAngularVelocity(bodyId, p_AngVelocity);
        }

        static void B2_ApplyForce(ObjectHandle p_Obj, glm::vec2* p_Force)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;

            B2BodyID body = GetPhysicsBody2D(entity);
            if (body.Index == -1)
            {
                KTN_CORE_ERROR("Entity does not have a physics body!");
                return;
            }

            b2BodyId bodyId = { body.Index, body.World, body.Generation };
            b2Body_ApplyForceToCenter(bodyId, { p_Force->x, p_Force->y }, true);
        }

        static void B2_ApplyLinearImpulse(ObjectHandle p_Obj, glm::vec2* p_Impulse)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;

            B2BodyID body = GetPhysicsBody2D(entity);
            if (body.Index == -1)
            {
                KTN_CORE_ERROR("Entity does not have a physics body!");
                return;
            }

            b2BodyId bodyId = { body.Index, body.World, body.Generation };
            b2Body_ApplyLinearImpulseToCenter(bodyId, { p_Impulse->x, p_Impulse->y }, true);
        }

        static void B2_ApplyAngularImpulse(ObjectHandle p_Obj, float p_Impulse)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;

            B2BodyID body = GetPhysicsBody2D(entity);
            if (body.Index == -1)
            {
                KTN_CORE_ERROR("Entity does not have a physics body!");
                return;
            }

            b2BodyId bodyId = { body.Index, body.World, body.Generation };
            b2Body_ApplyAngularImpulse(bodyId, p_Impulse, true);
        }

        static void B2_ApplyTorque(ObjectHandle p_Obj, float p_Torque)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;

            B2BodyID body = GetPhysicsBody2D(entity);
            if (body.Index == -1)
            {
                KTN_CORE_ERROR("Entity does not have a physics body!");
                return;
            }

            b2BodyId bodyId = { body.Index, body.World, body.Generation };
            b2Body_ApplyTorque(bodyId, p_Torque, true);
        }

        static void B2_GetGravity(ObjectHandle p_Obj, glm::vec2* p_OutGravity)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;

            auto scene = entity.GetScene();
            if (!scene->GetSystemManager()->HasSystem<B2Physics>())
            {
                KTN_CORE_ERROR("The scene does not have the B2Physics system.");
                p_OutGravity->x = p_OutGravity->y = 0.0f;
                return;
            }

            auto gravity = scene->GetSystemManager()->GetSystem<B2Physics>()->GetGravity(entity);
            p_OutGravity->x = gravity.x;
            p_OutGravity->y = gravity.y;
        }

        static void B2_GetRealGravity(ObjectHandle p_Obj, glm::vec2* p_OutGravity)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
                return;

            auto scene = entity.GetScene();
            if (!scene->GetSystemManager()->HasSystem<B2Physics>())
            {
                KTN_CORE_ERROR("The scene does not have the B2Physics system.");
                p_OutGravity->x = p_OutGravity->y = 0.0f;
                return;
            }

            auto gravity = scene->GetSystemManager()->GetSystem<B2Physics>()->GetRealGravity();
            p_OutGravity->x = gravity.x;
            p_OutGravity->y = gravity.y;
        }

        #pragma endregion

        #pragma region CharacterBody2DComponent

        static void CharacterBody2DComponent_MoveAndSlide(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            auto* scene = entity.GetScene();
            if (scene->GetSystemManager()->HasSystem<B2Physics>())
                scene->GetSystemManager()->GetSystem<B2Physics>()->MoveAndSlide(entity);
        }

        static void CharacterBody2DComponent_MoveAndCollide(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            auto* scene = entity.GetScene();
            if (scene->GetSystemManager()->HasSystem<B2Physics>())
                scene->GetSystemManager()->GetSystem<B2Physics>()->MoveAndCollide(entity);
        }

        static bool CharacterBody2DComponent_IsOnFloor(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<CharacterBody2DComponent>())
                return false;

            return entity.GetComponent<CharacterBody2DComponent>().OnFloor;
        }

        static bool CharacterBody2DComponent_IsOnWall(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<CharacterBody2DComponent>())
                return false;

            return entity.GetComponent<CharacterBody2DComponent>().OnWall;
        }

        static bool CharacterBody2DComponent_IsOnCeiling(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            KTN_CORE_VERIFY(entity);

            if (!entity.HasComponent<CharacterBody2DComponent>())
                return false;

            return entity.GetComponent<CharacterBody2DComponent>().OnCeiling;
        }

        #pragma endregion

        #pragma region AnimationComponent
        static bool AnimationComponent_IsPlaying(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return false;
            }

            if (!entity.HasComponent<AnimationComponent>())
                return false;

            return entity.GetComponent<AnimationComponent>().IsPlaying;
        }

        static bool AnimationComponent_SetBool(ObjectHandle p_Obj, MonoString* p_Name, bool p_Value)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return false;
            }

            if (!entity.HasComponent<AnimationComponent>())
                return false;

            auto name = MonoStringToString(p_Name);
            return entity.GetComponent<AnimationComponent>().SetBool(name, p_Value);
        }

        static bool AnimationComponent_SetFloat(ObjectHandle p_Obj, MonoString* p_Name, float p_Value)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return false;
            }

            if (!entity.HasComponent<AnimationComponent>())
                return false;

            auto name = MonoStringToString(p_Name);
            return entity.GetComponent<AnimationComponent>().SetFloat(name, p_Value);
        }

        static bool AnimationComponent_SetInt(ObjectHandle p_Obj, MonoString* p_Name, int p_Value)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return false;
            }

            if (!entity.HasComponent<AnimationComponent>())
                return false;

            auto name = MonoStringToString(p_Name);
            return entity.GetComponent<AnimationComponent>().SetInt(name, p_Value);
        }

        #pragma endregion

        #pragma region ImageComponent

        static ObjectHandle ImageComponent_GetImage(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return {};
            }

            if (!entity.HasComponent<ImageComponent>())
                return {};

            auto handle = entity.GetComponent<ImageComponent>().Handle;
            return { handle, 0, (int32_t)AssetType::Texture2D };
        }

        static void ImageComponent_SetImageWithUUID(ObjectHandle p_Obj, uint64_t p_UUID)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<ImageComponent>())
                return;

            auto& comp = entity.GetComponent<ImageComponent>();
            if (p_UUID == 0 || !AssetManager::Get()->IsAssetHandleValid(p_UUID))
            {
                comp.Handle = Texture2D::GetDefault();
                return;
            }

            comp.Handle = p_UUID;
        }

        static void ImageComponent_SetImageWithPath(ObjectHandle p_Obj, MonoString* p_Path)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<ImageComponent>())
                return;

            auto path   = MonoStringToString(p_Path);
            auto handle = AssetManager::Get()->GetHandleByPath(GetFileSystemPath(path).string());

            entity.GetComponent<ImageComponent>().Handle = handle ? handle : Texture2D::GetDefault();
        }

        static void ImageComponent_GetColor(ObjectHandle p_Obj, glm::vec4* p_Color)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<ImageComponent>())
                return;

            *p_Color = entity.GetComponent<ImageComponent>().Color;
        }

        static void ImageComponent_SetColor(ObjectHandle p_Obj, glm::vec4* p_Color)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<ImageComponent>())
                return;

            entity.GetComponent<ImageComponent>().Color = *p_Color;
        }

        #pragma endregion


        // UI

        #pragma region UICanvasComponent

        static int UICanvasComponent_GetRenderMode(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return 0;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return 0;

            return (int)entity.GetComponent<UICanvasComponent>().RenderMode;
        }

        static void UICanvasComponent_SetRenderMode(ObjectHandle p_Obj, int p_RenderMode)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return;

            entity.GetComponent<UICanvasComponent>().RenderMode = (UIRenderMode)p_RenderMode;
        }

        static int UICanvasComponent_GetScaleMode(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return 0;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return 0;

            return (int)entity.GetComponent<UICanvasComponent>().ScaleMode;
        }

        static void UICanvasComponent_SetScaleMode(ObjectHandle p_Obj, int p_ScaleMode)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return;

            entity.GetComponent<UICanvasComponent>().ScaleMode = (UIScaleMode)p_ScaleMode;
        }

        static uint64_t UICanvasComponent_GetCamera(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();
            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return 0ull;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return 0ull;

            return entity.GetComponent<UICanvasComponent>().Camera;
        }

        static void UICanvasComponent_SetCamera(ObjectHandle p_Obj, uint64_t p_Camera)
        {
            KTN_PROFILE_FUNCTION_LOW();
            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return;

            auto& comp            = entity.GetComponent<UICanvasComponent>();
            comp.Camera           = 0;
            comp.RenderTarget     = 0;

            if (p_Camera == 0)
                return;

            Entity cameraEntt     = FindWithUUID({ p_Camera, p_Obj.SceneHandle, p_Obj.Type });
            if (cameraEntt)
            {
                if (!cameraEntt.HasComponent<CameraComponent>())
                {
                    KTN_CORE_ERROR("Entity does not have CameraComponent!");
                    return;
                }

                comp.Camera       = p_Camera;
                comp.RenderTarget = cameraEntt.GetComponent<CameraComponent>().RenderTarget;
            }
        }

        static void UICanvasComponent_GetReferenceResolution(ObjectHandle p_Obj, glm::vec2* p_RefResolution)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return;

            *p_RefResolution = entity.GetComponent<UICanvasComponent>().ReferenceResolution;
        }

        static void UICanvasComponent_SetReferenceResolution(ObjectHandle p_Obj, glm::vec2* p_RefResolution)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return;

            entity.GetComponent<UICanvasComponent>().ReferenceResolution = *p_RefResolution;
        }

        static bool UICanvasComponent_ReceiveInput(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return false;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return false;

            return entity.GetComponent<UICanvasComponent>().ReceiveInput;
        }

        static void UICanvasComponent_SetReceiveInput(ObjectHandle p_Obj, bool p_ReceiveInput)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UICanvasComponent>())
                return;

            entity.GetComponent<UICanvasComponent>().ReceiveInput = p_ReceiveInput;
        }

        #pragma endregion

        #pragma region UIComponent

        static void UIComponent_GetAnchor(ObjectHandle p_Obj, glm::vec2* p_Anchor)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UIComponent>())
                return;

            *p_Anchor = entity.GetComponent<UIComponent>().Anchor;
        }

        static void UIComponent_SetAnchor(ObjectHandle p_Obj, glm::vec2* p_Anchor)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UIComponent>())
                return;

            entity.GetComponent<UIComponent>().Anchor = *p_Anchor;
        }

        static void UIComponent_GetSize(ObjectHandle p_Obj, glm::vec2* p_Size)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UIComponent>())
                return;

            *p_Size = entity.GetComponent<UIComponent>().Size;
        }

        static void UIComponent_SetSize(ObjectHandle p_Obj, glm::vec2* p_Size)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UIComponent>())
                return;

            entity.GetComponent<UIComponent>().Size = *p_Size;
        }

        static bool UIComponent_IsActive(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return false;
            }

            if (!entity.HasComponent<UIComponent>())
                return false;

            return entity.GetComponent<UIComponent>().Active;
        }

        static void UIComponent_SetActive(ObjectHandle p_Obj, bool p_Active)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return;
            }

            if (!entity.HasComponent<UIComponent>())
                return;

            entity.GetComponent<UIComponent>().Active = p_Active;
        }

        #pragma endregion

        #pragma region UIInputComponent

        static bool UIInputComponent_IsHovered(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return false;
            }

            if (!entity.HasComponent<UIInputComponent>())
                return false;

            return entity.GetComponent<UIInputComponent>().Hovered;
        }

        static bool UIInputComponent_IsPressed(ObjectHandle p_Obj)
        {
            KTN_PROFILE_FUNCTION_LOW();

            Entity entity = FindWithUUID(p_Obj);
            if (!entity)
            {
                KTN_CORE_ERROR("Invalid Object Handle!");
                return false;
            }

            if (!entity.HasComponent<UIInputComponent>())
                return false;

            return entity.GetComponent<UIInputComponent>().Pressed;
        }

        #pragma endregion

        std::string DemangleToKTNClassName(const std::string& p_MangledName) 
        {
            KTN_PROFILE_FUNCTION_LOW();

            auto n3pos = p_MangledName.find("N3");
            if (n3pos == std::string::npos) 
                return p_MangledName; // no need to demangle

            size_t currentPos = n3pos + 5;
            std::string result = "KTN.";

            while (currentPos < p_MangledName.length()) 
            {
                size_t numStart = currentPos;
                size_t numEnd = p_MangledName.find_first_not_of("0123456789", numStart);
                int segmentLength = std::stoi(p_MangledName.substr(numStart, numEnd - numStart));

                size_t pos = numEnd + segmentLength;
                std::string segment = p_MangledName.substr(numEnd, segmentLength);
                if (pos < p_MangledName.length() && p_MangledName[pos] == 'E')
                    return result + segment;

                currentPos = pos;
            }

            size_t numStart = n3pos + 5;
            size_t numEnd = p_MangledName.find_first_not_of("0123456789", numStart);
            if (numEnd != std::string::npos)
            {
                int length = std::stoi(p_MangledName.substr(numStart, numEnd - numStart));
                return result + p_MangledName.substr(numEnd, length);
            }

            return p_MangledName;
        }

        template <typename... Component>
        static void RegisterComponent()
        {
            KTN_PROFILE_FUNCTION_LOW();

            if (!s_ScriptGlueData)
                return;

            ([]()
            {
                std::string_view typeName = typeid(Component).name();
                size_t pos = typeName.find_last_of(':');
                std::string_view structName = typeName.substr(pos + 1);

                std::string managedTypename = DemangleToKTNClassName(std::string("KTN.") + std::string(structName.data()));

                MonoType* managedType = mono_reflection_type_from_name(managedTypename.data(), ScriptEngine::GetCoreAssemblyImage());
                if (!managedType)
                {
                    KTN_CORE_ERROR("Could not find component type {}", managedTypename);
                    return;
                }
                s_ScriptGlueData->EntityHasComponentFuncs[managedType] = [](Entity p_Entity) { return p_Entity.HasComponent<Component>(); };
            }(), ...);
        }
    }

    void ScriptGlue::RegisterComponents()
    {
        KTN_PROFILE_FUNCTION();

        if (!s_ScriptGlueData)
            return;

        s_ScriptGlueData->EntityHasComponentFuncs.clear();
        RegisterComponent<ALL_COMPONENTS>();
    }

    void ScriptGlue::RegisterFunctions()
    {
        KTN_PROFILE_FUNCTION();

        KTN_ADD_INTERNAL_CALL(GetScriptInstance);

        KTN_ADD_INTERNAL_CALL(Renderer_CreateRenderList);
        KTN_ADD_INTERNAL_CALL(Renderer_DestroyList);
        KTN_ADD_INTERNAL_CALL(Renderer_SubmitObject);
        KTN_ADD_INTERNAL_CALL(Renderer_SubmitObjectWithWorldBody);

        KTN_ADD_INTERNAL_CALL(FileSystem_Exists);
        KTN_ADD_INTERNAL_CALL(FileSystem_ReadFile);
        KTN_ADD_INTERNAL_CALL(FileSystem_WriteFile);
        KTN_ADD_INTERNAL_CALL(FileSystem_ReadFileBinary);
        KTN_ADD_INTERNAL_CALL(FileSystem_WriteFileBinary);
        KTN_ADD_INTERNAL_CALL(FileSystem_CreateDirectories);
        KTN_ADD_INTERNAL_CALL(FileSystem_Copy);
        KTN_ADD_INTERNAL_CALL(FileSystem_Move);
        KTN_ADD_INTERNAL_CALL(FileSystem_Rename);
        KTN_ADD_INTERNAL_CALL(FileSystem_Remove);
        KTN_ADD_INTERNAL_CALL(FileSystem_GetName);
        KTN_ADD_INTERNAL_CALL(FileSystem_GetStem);
        KTN_ADD_INTERNAL_CALL(FileSystem_GetExtension);
        KTN_ADD_INTERNAL_CALL(FileSystem_GetParent);
        KTN_ADD_INTERNAL_CALL(FileSystem_GetAbsolute);
        KTN_ADD_INTERNAL_CALL(FileSystem_GetRelative);
        KTN_ADD_INTERNAL_CALL(FileSystem_ReplaceExtension);
        KTN_ADD_INTERNAL_CALL(FileSystem_Normalize);
        KTN_ADD_INTERNAL_CALL(FileSystem_IsAbsolute);
        KTN_ADD_INTERNAL_CALL(FileSystem_IsRelative);
        KTN_ADD_INTERNAL_CALL(FileSystem_IsDirectory);
        KTN_ADD_INTERNAL_CALL(FileSystem_IsRegularFile);

        KTN_ADD_INTERNAL_CALL(Window_SetTitle);
        KTN_ADD_INTERNAL_CALL(Window_SetVsync);
        KTN_ADD_INTERNAL_CALL(Window_IsVsync);
        KTN_ADD_INTERNAL_CALL(Window_IsMaximized);
        KTN_ADD_INTERNAL_CALL(Window_IsMinimized);
        KTN_ADD_INTERNAL_CALL(Window_GetWidth);
        KTN_ADD_INTERNAL_CALL(Window_GetHeight);
        KTN_ADD_INTERNAL_CALL(Window_SetWidth);
        KTN_ADD_INTERNAL_CALL(Window_SetHeight);
        KTN_ADD_INTERNAL_CALL(Window_Resize);
        KTN_ADD_INTERNAL_CALL(Window_Close);

        KTN_ADD_INTERNAL_CALL(Object_Instantiate);
        KTN_ADD_INTERNAL_CALL(Object_Destroy);

        KTN_ADD_INTERNAL_CALL(AssetManager_FindWithPath);
        KTN_ADD_INTERNAL_CALL(AssetManager_IsAssetHandleValid);
        KTN_ADD_INTERNAL_CALL(AssetManager_IsAssetLoaded);

        KTN_ADD_INTERNAL_CALL(Time_GetTime);
        KTN_ADD_INTERNAL_CALL(Time_GetDeltaTime);

        KTN_ADD_INTERNAL_CALL(GameObject_HasComponent);
        KTN_ADD_INTERNAL_CALL(GameObject_FindWithTag);
        KTN_ADD_INTERNAL_CALL(GameObject_FindWithUUID);
        KTN_ADD_INTERNAL_CALL(GameObject_IsValid);

        KTN_ADD_INTERNAL_CALL(SceneManager_GetConfigLoadMode);
        KTN_ADD_INTERNAL_CALL(SceneManager_SetConfigLoadMode);
        KTN_ADD_INTERNAL_CALL(SceneManager_IsActive);
        KTN_ADD_INTERNAL_CALL(SceneManager_IsImported);
        KTN_ADD_INTERNAL_CALL(SceneManager_ImportScene);
        KTN_ADD_INTERNAL_CALL(SceneManager_ImportSceneAsync);
        KTN_ADD_INTERNAL_CALL(SceneManager_LoadSceneByPath);
        KTN_ADD_INTERNAL_CALL(SceneManager_LoadScene);
        KTN_ADD_INTERNAL_CALL(SceneManager_LoadSceneAsyncByPath);
        KTN_ADD_INTERNAL_CALL(SceneManager_LoadSceneAsync);
        KTN_ADD_INTERNAL_CALL(SceneManager_UnloadSceneByPath);
        KTN_ADD_INTERNAL_CALL(SceneManager_UnloadScene);
        KTN_ADD_INTERNAL_CALL(SceneManager_Pause);
        KTN_ADD_INTERNAL_CALL(SceneManager_IsPaused);

        KTN_ADD_INTERNAL_CALL(Scene_Pause);
        KTN_ADD_INTERNAL_CALL(Scene_IsPaused);
        KTN_ADD_INTERNAL_CALL(Scene_IsUUIDValid);
        KTN_ADD_INTERNAL_CALL(Scene_FindWithTag);

        KTN_ADD_INTERNAL_CALL(TagComponent_GetTag);
        KTN_ADD_INTERNAL_CALL(TagComponent_SetTag);

        KTN_ADD_INTERNAL_CALL(TransformComponent_GetLocalTranslation);
        KTN_ADD_INTERNAL_CALL(TransformComponent_SetLocalTranslation);

        KTN_ADD_INTERNAL_CALL(RuntimeComponent_IsEnabled);
        KTN_ADD_INTERNAL_CALL(RuntimeComponent_IsActive);
        KTN_ADD_INTERNAL_CALL(RuntimeComponent_SetEnabled);
        KTN_ADD_INTERNAL_CALL(RuntimeComponent_SetActive);

        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetString);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_SetString);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_SetFont);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetFontPath);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetFontName);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetColor);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_SetColor);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetBgColor);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_SetBgColor);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetCharBgColor);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_SetCharBgColor);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetDrawBg);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_SetDrawBg);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetKerning);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_SetKerning);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_GetLineSpacing);
        KTN_ADD_INTERNAL_CALL(TextRendererComponent_SetLineSpacing);

        KTN_ADD_INTERNAL_CALL(Input_IsKeyPressed);
        KTN_ADD_INTERNAL_CALL(Input_IsKeyJustReleased);
        KTN_ADD_INTERNAL_CALL(Input_IsKeyJustPressed);
        KTN_ADD_INTERNAL_CALL(Input_IsKeyJustHeld);
        KTN_ADD_INTERNAL_CALL(Input_IsMouseButtonPressed);
        KTN_ADD_INTERNAL_CALL(Input_IsMouseButtonReleased);
        KTN_ADD_INTERNAL_CALL(Input_IsControllerConnected);
        KTN_ADD_INTERNAL_CALL(Input_IsControllerButtonPressed);
        KTN_ADD_INTERNAL_CALL(Input_IsControllerButtonReleased);
        KTN_ADD_INTERNAL_CALL(Input_IsControllerButtonHeld);
        KTN_ADD_INTERNAL_CALL(Input_GetControllerAxis);
        KTN_ADD_INTERNAL_CALL(Input_GetConnectedControllerIDs);
        KTN_ADD_INTERNAL_CALL(Input_GetControllerName);
        KTN_ADD_INTERNAL_CALL(Input_GetMouseX);
        KTN_ADD_INTERNAL_CALL(Input_GetMouseY);

        KTN_ADD_INTERNAL_CALL(B2_CreateStaticBox);
        KTN_ADD_INTERNAL_CALL(B2_CreateStaticCircle);
        KTN_ADD_INTERNAL_CALL(B2_CreateRigidbodyBox);
        KTN_ADD_INTERNAL_CALL(B2_CreateRigidbodyCircle);
        KTN_ADD_INTERNAL_CALL(B2_GetWorldBodyPosition);
        KTN_ADD_INTERNAL_CALL(B2_SetWorldBodyPosition);
        KTN_ADD_INTERNAL_CALL(B2_GetWorldBodyRotation);
        KTN_ADD_INTERNAL_CALL(B2_SetWorldBodyRotation);
        KTN_ADD_INTERNAL_CALL(B2_GetWorldBodyLinearVelocity);
        KTN_ADD_INTERNAL_CALL(B2_SetWorldBodyLinearVelocity);
        KTN_ADD_INTERNAL_CALL(B2_GetWorldBodyShapeSize);
        KTN_ADD_INTERNAL_CALL(B2_SetWorldBodyBoxSize);
        KTN_ADD_INTERNAL_CALL(B2_SetWorldBodyCircleRadius);
        KTN_ADD_INTERNAL_CALL(B2_DestroyWorldBody);
        KTN_ADD_INTERNAL_CALL(B2_GetLinearVelocity);
        KTN_ADD_INTERNAL_CALL(B2_SetLinearVelocity);
        KTN_ADD_INTERNAL_CALL(B2_GetAngularVelocity);
        KTN_ADD_INTERNAL_CALL(B2_SetAngularVelocity);
        KTN_ADD_INTERNAL_CALL(B2_ApplyForce);
        KTN_ADD_INTERNAL_CALL(B2_ApplyLinearImpulse);
        KTN_ADD_INTERNAL_CALL(B2_ApplyAngularImpulse);
        KTN_ADD_INTERNAL_CALL(B2_ApplyTorque);
        KTN_ADD_INTERNAL_CALL(B2_GetGravity);
        KTN_ADD_INTERNAL_CALL(B2_GetRealGravity);

        KTN_ADD_INTERNAL_CALL(CharacterBody2DComponent_MoveAndSlide);
        KTN_ADD_INTERNAL_CALL(CharacterBody2DComponent_MoveAndCollide);
        KTN_ADD_INTERNAL_CALL(CharacterBody2DComponent_IsOnFloor);
        KTN_ADD_INTERNAL_CALL(CharacterBody2DComponent_IsOnWall);
        KTN_ADD_INTERNAL_CALL(CharacterBody2DComponent_IsOnCeiling);

        KTN_ADD_INTERNAL_CALL(AnimationComponent_IsPlaying);
        KTN_ADD_INTERNAL_CALL(AnimationComponent_SetBool);
        KTN_ADD_INTERNAL_CALL(AnimationComponent_SetFloat);
        KTN_ADD_INTERNAL_CALL(AnimationComponent_SetInt);

        KTN_ADD_INTERNAL_CALL(ImageComponent_GetImage);
        KTN_ADD_INTERNAL_CALL(ImageComponent_SetImageWithUUID);
        KTN_ADD_INTERNAL_CALL(ImageComponent_SetImageWithPath);
        KTN_ADD_INTERNAL_CALL(ImageComponent_GetColor);
        KTN_ADD_INTERNAL_CALL(ImageComponent_SetColor);

        // UI

        KTN_ADD_INTERNAL_CALL(UICanvasComponent_GetRenderMode);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_SetRenderMode);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_GetScaleMode);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_SetScaleMode);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_GetCamera);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_SetCamera);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_GetReferenceResolution);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_SetReferenceResolution);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_ReceiveInput);
        KTN_ADD_INTERNAL_CALL(UICanvasComponent_SetReceiveInput);

        KTN_ADD_INTERNAL_CALL(UIComponent_GetAnchor);
        KTN_ADD_INTERNAL_CALL(UIComponent_SetAnchor);
        KTN_ADD_INTERNAL_CALL(UIComponent_GetSize);
        KTN_ADD_INTERNAL_CALL(UIComponent_SetSize);
        KTN_ADD_INTERNAL_CALL(UIComponent_IsActive);
        KTN_ADD_INTERNAL_CALL(UIComponent_SetActive);

        KTN_ADD_INTERNAL_CALL(UIInputComponent_IsHovered);
        KTN_ADD_INTERNAL_CALL(UIInputComponent_IsPressed);
    }

    void ScriptGlue::Initialize(Unique<WindowService> p_WindowService)
    {
        KTN_PROFILE_FUNCTION_LOW();

        if (!s_ScriptGlueData)
            s_ScriptGlueData         = new ScriptGlueData();

        if (p_WindowService)
            s_ScriptGlueData->Window = std::move(p_WindowService);
        else
            s_ScriptGlueData->Window = CreateUnique<WindowService>();
    }

    void ScriptGlue::Shutdown()
    {
        KTN_PROFILE_FUNCTION_LOW();

        if (s_ScriptGlueData)
        {
            delete s_ScriptGlueData;
            s_ScriptGlueData = nullptr;
        }
    }

} // namespace KTN