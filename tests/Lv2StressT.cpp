#include "Lv2TestHost.h"
#include "Lv2Uris.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

int main(int argc, char** argv)
{
    if (argc < 4) {
        std::cerr << "Usage: lv2_stress_test <plugin-binary> <beat-a.json> <beat-b.json>\n";
        return 2;
    }

    const std::string binaryPath = argv[1];
    const std::string beatA = argv[2];
    const std::string beatB = argv[3];

    lv2test::Module mod(binaryPath);
    if (!mod.valid())
        return 1;

    const LV2_Descriptor* desc = mod.descriptor(0);
    if (!desc)
        return 1;

    lv2test::Instance inst(desc, 48000.0, ".", true, true);
    if (!inst.valid())
        return 1;

    int dummyAddr = 1;
    MOD_HMI_AddressingInfo hmiInfo {};
    hmiInfo.caps = static_cast<MOD_HMI_AddressingCapabilities>(
        MOD_HMI_AddressingCapability_LED | MOD_HMI_AddressingCapability_Value | MOD_HMI_AddressingCapability_Indicator);
    inst.hmiIface()->addressed(inst.handle(), batteur::lv2::PORT_MAIN, &dummyAddr, &hmiInfo);

    std::atomic<bool> done { false };

    std::thread audioThread([&]() {
        for (int i = 0; i < 400; ++i) {
            if (i % 25 == 0)
                inst.sendPatchSetPath(batteur::lv2::kBeatDescriptionUri, (i % 50 == 0) ? beatA : beatB);

            if (i % 17 == 0)
                inst.sendMidi(0, 0x90, 14, 100); // StartWithoutIntro

            if (i % 29 == 0)
                inst.sendMidi(0, 0x90, 15, 100); // Fill

            inst.run(256);
        }
        done.store(true, std::memory_order_release);
    });

    std::thread uiThread([&]() {
        while (!done.load(std::memory_order_acquire)) {
            auto* surf = inst.displayIface()->render(inst.handle(), 160, 64);
            (void)surf;
            char* xml = inst.midnamIface()->midnam(inst.handle());
            if (xml)
                inst.midnamIface()->free(xml);

            lv2test::StateStore store;
            inst.saveState(store, true);
            std::this_thread::yield();
        }
    });

    audioThread.join();
    uiThread.join();
    inst.worker().waitIdle();
    inst.hmiIface()->unaddressed(inst.handle(), batteur::lv2::PORT_MAIN);

    std::cout << "lv2_stress_test passed\n";
    return 0;
}
