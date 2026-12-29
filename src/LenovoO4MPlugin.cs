using System;
using FanControl.Plugins;

namespace FanControl.LenovoO4M
{
    internal sealed class O4MValueSensor : IPluginSensor
    {
        private readonly string _id;
        private readonly string _name;
        private readonly float?[] _backing;
        private readonly int _index;

        public O4MValueSensor(string id, string name, float?[] backing, int index)
        {
            _id = id;
            _name = name;
            _backing = backing;
            _index = index;
        }

        public string Id { get { return _id; } }
        public string Name { get { return _name; } }
        public float? Value { get { return _backing[_index]; } }
        public void Update() { }
    }

    internal sealed class O4MControlSensor : IPluginControlSensor2
    {
        private readonly IT8638EHardware _hw;
        private readonly int _channelIndex;
        private readonly string _id;
        private readonly string _name;
        private readonly string _pairedFanId;
        private float? _value;

        public O4MControlSensor(IT8638EHardware hw, int channelIndex, string id, string name, string pairedFanId)
        {
            _hw = hw;
            _channelIndex = channelIndex;
            _id = id;
            _name = name;
            _pairedFanId = pairedFanId;
        }

        public string Id { get { return _id; } }
        public string Name { get { return _name; } }
        public string PairedFanSensorId { get { return _pairedFanId; } }
        public float? Value { get { return _value; } }

        public void Set(float val)
        {
            int duty = (int)Math.Round(val);
            if (duty < 0) duty = 0;
            if (duty > 100) duty = 100;
            _value = duty;
            _hw.SetChannelDuty(_channelIndex, duty);
        }

        public void Reset()
        {
            _value = null;
            _hw.ResetChannel(_channelIndex);
        }

        public void Update()
        {
            int? d = _hw.GetChannelDuty(_channelIndex);
            _value = d.HasValue ? (float?)d.Value : null;
        }
    }

    public sealed class LenovoO4MPlugin : IPlugin2
    {
        private readonly IT8638EHardware _hw;
        private readonly float?[] _rpms = new float?[6];
        private readonly float?[] _temps = new float?[4];

        public LenovoO4MPlugin() : this(null) { }

        public LenovoO4MPlugin(IPluginLogger logger)
        {
            _hw = new IT8638EHardware(logger);
        }

        public string Name { get { return "Lenovo O4M (IT8638E EC)"; } }

        public void Initialize()
        {
            _hw.Initialize();
        }

        public void Load(IPluginSensorsContainer container)
        {
            if (!_hw.IsReady) return;

            _hw.UpdateAll(_rpms, _temps);

            container.FanSensors.Add(new O4MValueSensor("LenovoO4M/fan/cpu",    "CPU Fan (EC)",     _rpms, 0));
            container.FanSensors.Add(new O4MValueSensor("LenovoO4M/fan/rear",   "Rear Fan (EC)",    _rpms, 1));
            container.FanSensors.Add(new O4MValueSensor("LenovoO4M/fan/top1",   "Top Fan 1 (EC)",   _rpms, 2));
            container.FanSensors.Add(new O4MValueSensor("LenovoO4M/fan/top2",   "Top Fan 2 (EC)",   _rpms, 3));
            container.FanSensors.Add(new O4MValueSensor("LenovoO4M/fan/front1", "Front Fan 1 (EC)", _rpms, 4));
            container.FanSensors.Add(new O4MValueSensor("LenovoO4M/fan/front2", "Front Fan 2 (EC)", _rpms, 5));

            container.TempSensors.Add(new O4MValueSensor("LenovoO4M/temp/1", "IT8638E Temp 1", _temps, 0));
            container.TempSensors.Add(new O4MValueSensor("LenovoO4M/temp/2", "IT8638E Temp 2", _temps, 1));
            container.TempSensors.Add(new O4MValueSensor("LenovoO4M/temp/3", "IT8638E Temp 3", _temps, 2));
            container.TempSensors.Add(new O4MValueSensor("LenovoO4M/temp/4", "IT8638E Temp 4", _temps, 3));

            container.ControlSensors.Add(new O4MControlSensor(_hw, 0, "LenovoO4M/ctrl/cpu",  "EC CPU Fan",          "LenovoO4M/fan/cpu"));
            container.ControlSensors.Add(new O4MControlSensor(_hw, 1, "LenovoO4M/ctrl/rear", "EC Rear Fan",         "LenovoO4M/fan/rear"));
            container.ControlSensors.Add(new O4MControlSensor(_hw, 2, "LenovoO4M/ctrl/case", "EC Top + Front Fans", "LenovoO4M/fan/top1"));
        }

        public void Update()
        {
            if (!_hw.IsReady) return;
            _hw.UpdateAll(_rpms, _temps);
        }

        public void Close()
        {
            _hw.Dispose();
        }
    }
}
