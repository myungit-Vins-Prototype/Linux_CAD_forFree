#pragma once
#include <cstddef>
#include <cstdint>

namespace ForgeCad {
// Zero indica una misura assente. Con RAM esaurita si comunica un byte
// per impedire nuove prenotazioni delle cache facoltative.
std::uint64_t availableMemoryBytes();

struct ProcessMemory {
    std::uint64_t residentBytes = 0, peakBytes = 0;
};
ProcessMemory processMemory();

// Richiesta facoltativa dopo una riduzione importante. Il successo della
// richiesta non garantisce un calo della memoria residente del processo.
bool releaseUnusedHeapMemory();

// Memoria privata senza file. L'ultima copia del blocco libera la regione
// intera. Con un risultato nullo il chiamante mantiene il vettore Qt.
namespace NativeMemory {
void *allocateMeshPages(std::size_t bytes) noexcept;
void freeMeshPages(void *address, std::size_t bytes) noexcept;
}
}
