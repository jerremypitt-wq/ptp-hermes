#pragma once
#include "horizon_target.h"

#ifdef HORIZON_UI
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

// Наблюдения о контактах в локальном канале подразделения. Это не чтение
// удалённой конфигурации и не подтверждение личности: только факт, что
// получен пакет, декодированный на совместимом канале. После перезагрузки
// наблюдения не восстанавливаются.
class HorizonGroupContacts
{
  public:
    static constexpr size_t kMaxPeers = 250;
    static constexpr size_t kMaxKeyBytes = 32;

    // Изменение локального номера, имени, ID, роли, режима шифрования или
    // ключа обнуляет наблюдения. Вторичный канал с пустым PSK наследует ключ
    // основного, поэтому его тоже включаем в подпись. Только RAM, не журнал.
    // Имя канала в nanopb занимает 12 байт, ключ не длиннее 32 байт.
    bool configure(bool ready, uint8_t channel, const char *name, uint32_t id,
                   const uint8_t *key, size_t keyLen, uint8_t role = 0, bool aead = false,
                   const uint8_t *inheritedKey = nullptr, size_t inheritedKeyLen = 0)
    {
        if (!ready || keyLen > kMaxKeyBytes || (keyLen && !key) ||
            inheritedKeyLen > kMaxKeyBytes || (inheritedKeyLen && !inheritedKey))
            return clear();
        std::string next;
        next.push_back(static_cast<char>(channel));
        for (size_t i = 0; name && i < 12 && name[i]; ++i)
            next.push_back(name[i]);
        next.push_back('\0');
        for (unsigned i = 0; i < 4; ++i)
            next.push_back(static_cast<char>(id >> (i * 8)));
        next.push_back(static_cast<char>(role));
        next.push_back(static_cast<char>(aead));
        next.push_back(static_cast<char>(keyLen));
        if (keyLen)
            next.append(reinterpret_cast<const char *>(key), keyLen);
        next.push_back(static_cast<char>(inheritedKeyLen));
        if (inheritedKeyLen)
            next.append(reinterpret_cast<const char *>(inheritedKey), inheritedKeyLen);
        bool changed = !active_ || signature_ != next;
        if (changed) {
            peers_.clear();
            signature_ = next; // RAM only; not logged or stored
        }
        channel_ = channel;
        active_ = true;
        return changed;
    }

    // decoded=true только после проверки discriminator у MeshPacket;
    // вызывающий также исключает свои пакеты и лички, зашифрованные PKI.
    bool observe(uint32_t from, uint8_t channel, bool decoded)
    {
        if (!active_ || !decoded || !from || from == UINT32_MAX || channel != channel_ || contains(from) ||
            peers_.size() >= kMaxPeers)
            return false;
        peers_.push_back(from);
        return true;
    }

    bool contains(uint32_t node) const
    {
        if (!active_)
            return false;
        for (uint32_t peer : peers_)
            if (peer == node)
                return true;
        return false;
    }

    void remove(uint32_t node)
    {
        for (auto it = peers_.begin(); it != peers_.end(); ++it) {
            if (*it == node) {
                peers_.erase(it);
                break;
            }
        }
    }

    bool clear()
    {
        bool changed = active_ || !peers_.empty();
        peers_.clear();
        signature_.clear();
        active_ = false;
        return changed;
    }

  private:
    std::string signature_;
    std::vector<uint32_t> peers_;
    uint8_t channel_ = 0;
    bool active_ = false;
};
#endif // HORIZON_UI
