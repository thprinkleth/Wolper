#pragma once

// Microsoft::WRL::ComPtr as the renderers use it.

#include <cstddef>
#include <type_traits>
#include <utility>

#include "../d3d11web_win32.h"

namespace Microsoft::WRL {
    template<class T>
    class ComPtr {
    public:
        using InterfaceType = T;

        ComPtr() = default;
        ComPtr(std::nullptr_t) {}

        template<class U, class = std::enable_if_t<std::is_convertible_v<U*, T*>>>
        ComPtr(U* other) : pointer_(other) {
            Hold();
        }

        ComPtr(const ComPtr& other) : pointer_(other.pointer_) {
            Hold();
        }

        template<class U, class = std::enable_if_t<std::is_convertible_v<U*, T*>>>
        ComPtr(const ComPtr<U>& other) : pointer_(other.Get()) {
            Hold();
        }

        ComPtr(ComPtr&& other) noexcept : pointer_(std::exchange(other.pointer_, nullptr)) {}

        template<class U, class = std::enable_if_t<std::is_convertible_v<U*, T*>>>
        ComPtr(ComPtr<U>&& other) noexcept : pointer_(other.Detach()) {}

        ~ComPtr() {
            Let();
        }

        ComPtr& operator=(std::nullptr_t) {
            Reset();
            return *this;
        }

        ComPtr& operator=(T* other) {
            if (pointer_ != other) ComPtr(other).Swap(*this);
            return *this;
        }

        ComPtr& operator=(const ComPtr& other) {
            if (pointer_ != other.pointer_) ComPtr(other).Swap(*this);
            return *this;
        }

        template<class U, class = std::enable_if_t<std::is_convertible_v<U*, T*>>>
        ComPtr& operator=(const ComPtr<U>& other) {
            ComPtr(other).Swap(*this);
            return *this;
        }

        ComPtr& operator=(ComPtr&& other) noexcept {
            ComPtr(std::move(other)).Swap(*this);
            return *this;
        }

        template<class U, class = std::enable_if_t<std::is_convertible_v<U*, T*>>>
        ComPtr& operator=(ComPtr<U>&& other) noexcept {
            ComPtr(std::move(other)).Swap(*this);
            return *this;
        }

        void Swap(ComPtr& other) noexcept {
            std::swap(pointer_, other.pointer_);
        }

        T* Get() const {
            return pointer_;
        }

        T* operator->() const {
            return pointer_;
        }

        operator bool() const {
            return pointer_ != nullptr;
        }

        T* const* GetAddressOf() const {
            return &pointer_;
        }

        T** GetAddressOf() {
            return &pointer_;
        }

        T** ReleaseAndGetAddressOf() {
            Let();
            return &pointer_;
        }

        // As WRL's: taking the address lets go of what is held first.
        T** operator&() {
            return ReleaseAndGetAddressOf();
        }

        T* Detach() {
            return std::exchange(pointer_, nullptr);
        }

        void Attach(T* other) {
            Let();
            pointer_ = other;
        }

        ULONG Reset() {
            T* held = std::exchange(pointer_, nullptr);
            return held ? held->Release() : 0;
        }

        HRESULT CopyTo(T** out) const {
            Hold();
            *out = pointer_;
            return S_OK;
        }

        template<class U>
        HRESULT As(ComPtr<U>* out) const {
            return As(out->ReleaseAndGetAddressOf());
        }

        // `As(&other)` arrives here, as `&` on a ComPtr gives its address.
        template<class U>
        HRESULT As(U** out) const {
            if (!pointer_) return E_POINTER;
            return pointer_->QueryInterface(__uuidof(U), reinterpret_cast<void**>(out));
        }

    private:
        void Hold() const {
            if (pointer_) pointer_->AddRef();
        }

        void Let() {
            if (T* held = std::exchange(pointer_, nullptr)) held->Release();
        }

        T* pointer_ = nullptr;
    };

    template<class T, class U>
    bool operator==(const ComPtr<T>& a, const ComPtr<U>& b) {
        return a.Get() == b.Get();
    }

    template<class T>
    bool operator==(const ComPtr<T>& a, std::nullptr_t) {
        return a.Get() == nullptr;
    }

    template<class T, class U>
    bool operator<(const ComPtr<T>& a, const ComPtr<U>& b) {
        return a.Get() < b.Get();
    }
} // namespace Microsoft::WRL
