// Rewrites slave_config.h for a generated project. Only the values called out
// in the app spec are ever changed: SLAVE_ID, SLAVE_NAME, DEVICE_COUNT,
// DEVICE_NAMES, DEVICE_CURRENT_LIMIT_A, DEVICE_DEFAULT_ON, plus the hardware
// pin/calibration arrays that must be resized to match DEVICE_COUNT using the
// fixed working-prototype pin assignments. Every other line in the copied
// project is left untouched.

'use strict';

const { escapeCString } = require('./validation');

// Fixed hardware pin assignments (real working Slave prototype). GPIO 6-11 are
// reserved for internal SPI flash and are intentionally never used here.
const FIXED_OUTPUT_PINS = [33, 25, 26, 27, 13];
const FIXED_CURRENT_SENSOR_PINS = [36, 39, 34, 35, 32];
const DEFAULT_CURRENT_OFFSET_MV = 0.0;
const DEFAULT_CURRENT_MV_PER_AMP = 185.0;

function formatCString(value) {
  return `"${escapeCString(value)}"`;
}

function formatFloatLiteral(value) {
  const num = Number(value);
  let text = num.toFixed(6).replace(/0+$/, '').replace(/\.$/, '');
  if (!text.includes('.')) text += '.0';
  return `${text}f`;
}

function formatArrayBody(values, indent = '  ') {
  return values.map((v) => `${indent}${v}`).join(',\n');
}

function replaceDefine(text, name, value) {
  const pattern = new RegExp(`(^\\s*#define\\s+${name}\\s+).*$`, 'm');
  if (!pattern.test(text)) {
    throw new Error(`Could not find #define ${name} in slave_config.h.`);
  }
  return text.replace(pattern, (_match, head) => `${head}${value}`);
}

function replaceStaticArray(text, arrayName, values) {
  const pattern = new RegExp(
    `(static\\s+const\\s+[^=]+?\\s+${arrayName}\\s*\\[\\s*DEVICE_COUNT\\s*\\]\\s*=\\s*\\{)([\\s\\S]*?)(\\n\\};)`
  );
  if (!pattern.test(text)) {
    throw new Error(`Could not find ${arrayName} in slave_config.h.`);
  }
  return text.replace(pattern, (_match, head, _body, tail) => `${head}\n${formatArrayBody(values)}${tail}`);
}

// slaveConfig: { slaveId, slaveName, devices: [{ name, currentLimitA, defaultOn }] }
function generateConfigHeader(originalText, slaveConfig) {
  const deviceCount = slaveConfig.devices.length;

  const deviceNames = slaveConfig.devices.map((d) => formatCString(d.name));
  const currentLimits = slaveConfig.devices.map((d) => formatFloatLiteral(d.currentLimitA));
  const defaultStates = slaveConfig.devices.map((d) => (d.defaultOn ? 'true' : 'false'));

  const outputPins = FIXED_OUTPUT_PINS.slice(0, deviceCount);
  const sensorPins = FIXED_CURRENT_SENSOR_PINS.slice(0, deviceCount);
  const offsetsMv = new Array(deviceCount).fill(formatFloatLiteral(DEFAULT_CURRENT_OFFSET_MV));
  const mvPerAmp = new Array(deviceCount).fill(formatFloatLiteral(DEFAULT_CURRENT_MV_PER_AMP));
  const storedFaults = new Array(deviceCount).fill('false');

  let updated = originalText;
  updated = replaceDefine(updated, 'SLAVE_ID', String(slaveConfig.slaveId));
  updated = replaceDefine(updated, 'SLAVE_NAME', formatCString(slaveConfig.slaveName));
  updated = replaceDefine(updated, 'DEVICE_COUNT', String(deviceCount));

  updated = replaceStaticArray(updated, 'DEVICE_OUTPUT_PINS', outputPins);
  updated = replaceStaticArray(updated, 'DEVICE_CURRENT_SENSOR_PINS', sensorPins);
  updated = replaceStaticArray(updated, 'DEVICE_NAMES', deviceNames);
  updated = replaceStaticArray(updated, 'DEVICE_CURRENT_LIMIT_A', currentLimits);
  updated = replaceStaticArray(updated, 'DEVICE_DEFAULT_ON', defaultStates);
  updated = replaceStaticArray(updated, 'DEVICE_CURRENT_OFFSET_MV', offsetsMv);
  updated = replaceStaticArray(updated, 'DEVICE_CURRENT_MV_PER_AMP', mvPerAmp);
  updated = replaceStaticArray(updated, 'DEVICE_STORED_FAULT', storedFaults);

  return updated;
}

module.exports = {
  FIXED_OUTPUT_PINS,
  FIXED_CURRENT_SENSOR_PINS,
  formatCString,
  formatFloatLiteral,
  replaceDefine,
  replaceStaticArray,
  generateConfigHeader,
};
