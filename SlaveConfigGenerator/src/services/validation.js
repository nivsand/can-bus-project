// Pure validation + sanitization rules shared by inline UI validation and the
// pre-create check. No Electron or filesystem dependency so it stays easy to
// reason about and reuse from main.js.

'use strict';

const SLAVE_ID_MIN = 1;
const SLAVE_ID_MAX = 99;
const MIN_DEVICES = 1;
const MAX_DEVICES = 5;

function isBlank(value) {
  return typeof value !== 'string' || value.trim().length === 0;
}

function parseIntStrict(value) {
  if (typeof value === 'number') return Number.isInteger(value) ? value : NaN;
  const text = String(value).trim();
  if (!/^-?\d+$/.test(text)) return NaN;
  return parseInt(text, 10);
}

function parseFloatStrict(value) {
  if (typeof value === 'number') return value;
  const text = String(value).trim();
  if (text === '' || !/^-?\d*\.?\d+$/.test(text)) return NaN;
  return parseFloat(text);
}

// Escapes a string for safe embedding inside a C/C++ string literal.
function escapeCString(value) {
  return String(value)
    .replace(/\\/g, '\\\\')
    .replace(/"/g, '\\"')
    .replace(/\r/g, ' ')
    .replace(/\n/g, ' ');
}

// Produces a filesystem-safe token: letters, digits, underscore, hyphen only.
function sanitizeForFilesystem(name) {
  const collapsed = String(name)
    .trim()
    .replace(/[^A-Za-z0-9_-]+/g, '_')
    .replace(/_+/g, '_')
    .replace(/^_+|_+$/g, '');
  return collapsed || 'Slave';
}

function validateDevice(device, index) {
  const errors = {};
  const label = `Device ${index + 1}`;

  if (isBlank(device.name)) {
    errors.name = `${label} name must not be empty.`;
  }

  if (isBlank(String(device.currentLimitA ?? ''))) {
    errors.currentLimitA = `${label} current limit must not be empty.`;
  } else {
    const limit = parseFloatStrict(device.currentLimitA);
    if (!Number.isFinite(limit) || limit <= 0) {
      errors.currentLimitA = `${label} current limit must be a positive number.`;
    }
  }

  if (device.defaultOn !== true && device.defaultOn !== false) {
    errors.defaultOn = `${label} default state must be ON or OFF.`;
  }

  return errors;
}

function validateSlaveShape(slave) {
  const errors = {};

  if (isBlank(slave.slaveName)) {
    errors.slaveName = 'Slave name must not be empty.';
  }

  if (isBlank(String(slave.slaveId ?? ''))) {
    errors.slaveId = 'Slave ID must not be empty.';
  } else {
    const id = parseIntStrict(slave.slaveId);
    if (!Number.isInteger(id) || id < SLAVE_ID_MIN || id > SLAVE_ID_MAX) {
      errors.slaveId = `Slave ID must be an integer between ${SLAVE_ID_MIN} and ${SLAVE_ID_MAX}.`;
    }
  }

  const devices = Array.isArray(slave.devices) ? slave.devices : [];
  if (devices.length < MIN_DEVICES || devices.length > MAX_DEVICES) {
    errors.deviceCount = `Number of devices must be between ${MIN_DEVICES} and ${MAX_DEVICES}.`;
  }

  const deviceErrors = devices.map((device, index) => validateDevice(device, index));

  return { errors, deviceErrors };
}

// Validates every slave, including cross-slave uniqueness of Slave ID.
// Returns { valid, results: [{ slaveErrors, deviceErrors }] } aligned by index.
function validateAllSlaves(slaves) {
  const list = Array.isArray(slaves) ? slaves : [];
  const idCounts = new Map();

  for (const slave of list) {
    const id = parseIntStrict(slave.slaveId);
    if (Number.isInteger(id)) {
      idCounts.set(id, (idCounts.get(id) || 0) + 1);
    }
  }

  const results = list.map((slave) => {
    const { errors, deviceErrors } = validateSlaveShape(slave);
    const id = parseIntStrict(slave.slaveId);
    if (Number.isInteger(id) && idCounts.get(id) > 1) {
      errors.slaveId = 'Slave ID must be unique across all slaves.';
    }
    return { slaveErrors: errors, deviceErrors };
  });

  const valid = results.every(
    (r) => Object.keys(r.slaveErrors).length === 0 && r.deviceErrors.every((d) => Object.keys(d).length === 0)
  ) && list.length > 0;

  return { valid, results };
}

module.exports = {
  SLAVE_ID_MIN,
  SLAVE_ID_MAX,
  MIN_DEVICES,
  MAX_DEVICES,
  isBlank,
  parseIntStrict,
  parseFloatStrict,
  escapeCString,
  sanitizeForFilesystem,
  validateDevice,
  validateSlaveShape,
  validateAllSlaves,
};
