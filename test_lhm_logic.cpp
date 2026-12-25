// Etappe 11 (v1.0.1): LibreHardwareMonitor data.json regression tests.
// Includes Kevin's confirmed AMD sensor (55,1 °C, nested Children,
// German decimal comma). No network, no mining.
#include "lhm_logic.h"
#include "app_logic.h"
#include <cmath>
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

int main() {
    // --- value parsing: comma, dot, unicode degree, implausible text ---
    double v = 0;
    CHECK(kn::parseTemperatureText("55,1 \xC2\xB0" "C", v) && near(v, 55.1));
    CHECK(kn::parseTemperatureText("55.1 \xC2\xB0" "C", v) && near(v, 55.1));
    CHECK(kn::parseTemperatureText(" 80 \xC2\xB0" "C ", v) && near(v, 80.0));
    CHECK(kn::parseTemperatureText("-1 \xC2\xB0" "C", v) && near(v, -1.0));
    CHECK(!kn::parseTemperatureText("", v));
    CHECK(!kn::parseTemperatureText("kein Wert", v));
    CHECK(!kn::parseTemperatureText("55,1,2", v));
    CHECK(kn::plausibleTemperatureC(55.1));
    CHECK(!kn::plausibleTemperatureC(-1));
    CHECK(!kn::plausibleTemperatureC(121));
    CHECK(!kn::plausibleTemperatureC(NAN));

    // --- Kevin regression: nested Children, /amdcpu/0/temperature/2 ---
    const std::string kevinJson = R"JSON({
      "id": 0, "Text": "Sensor", "Children": [
        {"id": 1, "Text": "LX15 Pro", "Children": [
          {"id": 2, "Text": "AMD Ryzen 7 5825U", "HardwareId": "/amdcpu/0", "Children": [
            {"id": 3, "Text": "Temperatures", "Children": [
              {"id": 4, "Text": "Core #1", "SensorId": "/amdcpu/0/temperature/0",
               "Type": "Temperature", "Value": "52,0 °C", "Min": "45,0 °C", "Max": "60,0 °C", "Children": []},
              {"id": 5, "Text": "Core (Tctl/Tdie)", "SensorId": "/amdcpu/0/temperature/2",
               "Type": "Temperature", "Value": "55,1 °C", "RawValue": "55,1 °C",
               "Min": "45,9 °C", "Max": "55,1 °C", "Children": []}
            ]}
          ]},
          {"id": 6, "Text": "AMD Radeon Graphics", "HardwareId": "/amdgpu/0", "Children": [
            {"id": 7, "Text": "GPU Core", "SensorId": "/amdgpu/0/temperature/0",
             "Type": "Temperature", "Value": "48,5 °C", "Children": []}
          ]}
        ]}
      ]
    })JSON";
    {
        const kn::LhmResult r = kn::parseLhmDataJson(kevinJson);
        CHECK(r.cpuStatus == kn::LhmStatus::Ok);
        CHECK(r.cpu.valid && near(r.cpu.valueC, 55.1));
        CHECK(r.cpu.sensorId == "/amdcpu/0/temperature/2");
        CHECK(r.cpu.sensorName == "Core (Tctl/Tdie)");
        CHECK(r.gpuStatus == kn::LhmStatus::Ok);
        CHECK(r.gpu.valid && near(r.gpu.valueC, 48.5));
        CHECK(r.temperatureSensorsSeen == 3);
        // Fail-closed thermal decision with the real value, fresh vs stale.
        CHECK(kn::thermalDecision(r.cpu.valueC, 80, 1000, 12000) == kn::ThermalDecision::Safe);
        CHECK(kn::thermalDecision(r.cpu.valueC, 80, 12001, 12000) == kn::ThermalDecision::Stale);
        // Manual selection overrides priority; unknown manual id = NoSensor.
        const kn::LhmResult manual = kn::parseLhmDataJson(kevinJson, "/amdcpu/0/temperature/0");
        CHECK(manual.cpu.valid && near(manual.cpu.valueC, 52.0));
        const kn::LhmResult missing = kn::parseLhmDataJson(kevinJson, "/amdcpu/0/temperature/99");
        CHECK(missing.cpuStatus == kn::LhmStatus::NoSensor && !missing.cpu.valid);
    }

    // --- Intel package sensor, decimal dot, numeric RawValue ---
    {
        const std::string intelJson = R"JSON({"Text":"Sensor","Children":[{"Text":"PC","Children":[
          {"Text":"Intel Core i7","HardwareId":"/intelcpu/0","Children":[
            {"Text":"CPU Core #1","SensorId":"/intelcpu/0/temperature/0","Type":"Temperature","Value":"70.0 °C","Children":[]},
            {"Text":"CPU Package","SensorId":"/intelcpu/0/temperature/16","Type":"Temperature","Value":"66.5 °C","RawValue":66.5,"Children":[]}
          ]},
          {"Text":"NVIDIA GeForce","HardwareId":"/nvidiagpu/0","Children":[
            {"Text":"GPU Core","SensorId":"/nvidiagpu/0/temperature/0","Type":"Temperature","Value":"61.0 °C","Children":[]},
            {"Text":"GPU Hot Spot","SensorId":"/nvidiagpu/0/temperature/2","Type":"Temperature","Value":"74.0 °C","Children":[]}
          ]}
        ]}]})JSON";
        const kn::LhmResult r = kn::parseLhmDataJson(intelJson);
        CHECK(r.cpu.valid && near(r.cpu.valueC, 66.5));
        CHECK(r.cpu.sensorName == "CPU Package");
        CHECK(r.gpu.valid && near(r.gpu.valueC, 74.0));  // hot spot ranks first
    }

    // --- missing / invalid / broken input stays fail-closed ---
    {
        const kn::LhmResult none = kn::parseLhmDataJson(R"({"Text":"Sensor","Children":[]})");
        CHECK(none.cpuStatus == kn::LhmStatus::NoSensor && !none.cpu.valid);
        CHECK(none.gpuStatus == kn::LhmStatus::NoSensor && !none.gpu.valid);

        const std::string invalidJson = R"JSON({"Children":[{"HardwareId":"/amdcpu/0","Children":[
          {"Text":"Core (Tctl/Tdie)","SensorId":"/amdcpu/0/temperature/2","Type":"Temperature","Value":"-1 °C","Children":[]}
        ]}]})JSON";
        const kn::LhmResult invalid = kn::parseLhmDataJson(invalidJson);
        CHECK(invalid.cpuStatus == kn::LhmStatus::InvalidValue && !invalid.cpu.valid);

        CHECK(kn::parseLhmDataJson("").cpuStatus == kn::LhmStatus::ParseError);
        CHECK(kn::parseLhmDataJson("kein json").cpuStatus == kn::LhmStatus::ParseError);
        CHECK(kn::parseLhmDataJson("{\"Children\":[").cpuStatus == kn::LhmStatus::ParseError);
        CHECK(kn::parseLhmDataJson(std::string(kn::kMaxLhmJsonBytes + 1, ' ')).cpuStatus ==
              kn::LhmStatus::ParseError);
        // Non-temperature sensors are ignored.
        const std::string loadJson = R"JSON({"Children":[{"HardwareId":"/amdcpu/0","Children":[
          {"Text":"CPU Total","SensorId":"/amdcpu/0/load/0","Type":"Load","Value":"12,5 %","Children":[]}
        ]}]})JSON";
        const kn::LhmResult load = kn::parseLhmDataJson(loadJson);
        CHECK(load.cpuStatus == kn::LhmStatus::NoSensor);
        CHECK(load.temperatureSensorsSeen == 0);
    }

    // --- LHM settings roundtrip + validation ---
    {
        kn::Settings s;
        s.lhmHost = "127.0.0.1"; s.lhmPort = 8086;
        s.cpuSensorId = "/amdcpu/0/temperature/2";
        const kn::Settings r = kn::parseSettings(kn::serializeSettings(s), 8);
        CHECK(r.lhmHost == "127.0.0.1" && r.lhmPort == 8086);
        CHECK(r.cpuSensorId == "/amdcpu/0/temperature/2");
        const kn::Settings bad = kn::parseSettings(
            "lhmHost=http://evil.example/x\nlhmPort=99999\ncpuSensorId=bad id\n", 8);
        CHECK(bad.lhmHost == "localhost" && bad.lhmPort == 8085);
        CHECK(bad.cpuSensorId.empty());
        const kn::Settings d = kn::parseSettings("", 8);
        CHECK(d.lhmHost == "localhost" && d.lhmPort == 8085);
    }


    // --- Etappe 12: sensor list / integrated GPU / manual any-id ---
    {
        // Kevin-like: 7 temperature sensors, none of them a GPU sensor.
        // The list must show all of them for diagnosis, GPU stays
        // NoSensor (fail-closed, no invented value).
        const std::string json = R"JSON({"Children":[{"Text":"AMD Ryzen 7 5825U","HardwareId":"/amdcpu/0","Children":[
          {"Text":"Core (Tctl/Tdie)","SensorId":"/amdcpu/0/temperature/2","Type":"Temperature","Value":"46,8 \u00b0C","Children":[]},
          {"Text":"Core #1","SensorId":"/amdcpu/0/temperature/3","Type":"Temperature","Value":"45,0 \u00b0C","Children":[]}
        ]},{"Text":"Mainboard","HardwareId":"/lpc/nct6798d/0","Children":[
          {"Text":"Temperature #1","SensorId":"/lpc/nct6798d/0/temperature/0","Type":"Temperature","Value":"38,0 \u00b0C","Children":[]}
        ]}]})JSON";
        const kn::LhmResult r = kn::parseLhmDataJson(json);
        CHECK(r.cpuStatus == kn::LhmStatus::Ok && r.cpu.valueC == 46.8);
        CHECK(r.gpuStatus == kn::LhmStatus::NoSensor && !r.gpu.valid);
        CHECK(r.allTemperatureSensors.size() == 3);
        CHECK(r.allTemperatureSensors[0].classification == "CPU");
        CHECK(r.allTemperatureSensors[2].classification == "sonstige");
        // Manual GPU selection may name a delivered sensor directly.
        const kn::LhmResult manual = kn::parseLhmDataJson(
            json, "", "/lpc/nct6798d/0/temperature/0");
        CHECK(manual.gpuStatus == kn::LhmStatus::Ok &&
              manual.gpu.valueC == 38.0);
        // Integrated AMD GPU as newer LHM exposes it: /gpu-amd/0.
        const std::string gpuJson = R"JSON({"Children":[
          {"Text":"AMD Radeon Graphics","HardwareId":"/gpu-amd/0","Children":[
            {"Text":"GPU Core","SensorId":"/gpu-amd/0/temperature/0","Type":"Temperature","Value":"52,5 \u00b0C","Children":[]}
          ]}]})JSON";
        const kn::LhmResult g = kn::parseLhmDataJson(gpuJson);
        CHECK(g.gpuStatus == kn::LhmStatus::Ok && g.gpu.valueC == 52.5);
        CHECK(g.allTemperatureSensors.size() == 1 &&
              g.allTemperatureSensors[0].classification == "GPU");
    }

    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("lhm_logic ok\n");
    return 0;
}
