'use strict';

const fs = require('fs');
const path = require('path');

const { sanitizeForFilesystem } = require('./validation');
const { generateConfigHeader } = require('./configWriter');

const REQUIRED_FILES = [
  'slave_config.h',
  'slave_device.cpp',
  'slave_device.h',
  'slave_can.cpp',
  'slave_can.h',
  'slave_protocol.cpp',
  'slave_protocol.h',
];

const REQUIRED_CONFIG_TOKENS = [
  'SLAVE_ID',
  'SLAVE_NAME',
  'DEVICE_COUNT',
  'DEVICE_NAMES',
  'DEVICE_CURRENT_LIMIT_A',
  'DEVICE_DEFAULT_ON',
  'DEVICE_OUTPUT_PINS',
  'DEVICE_CURRENT_SENSOR_PINS',
  'DEVICE_CURRENT_OFFSET_MV',
  'DEVICE_CURRENT_MV_PER_AMP',
  'DEVICE_STORED_FAULT',
];

function validateSourceProject(sourcePath) {
  if (!sourcePath || !fs.existsSync(sourcePath) || !fs.statSync(sourcePath).isDirectory()) {
    throw new Error('Source Slave project folder does not exist.');
  }

  const entries = fs.readdirSync(sourcePath);
  const inoFiles = entries.filter((f) => f.toLowerCase().endsWith('.ino'));
  if (inoFiles.length !== 1) {
    throw new Error('Source Slave project folder must contain exactly one Arduino .ino file.');
  }

  const missing = REQUIRED_FILES.filter((name) => !fs.existsSync(path.join(sourcePath, name)));
  if (missing.length > 0) {
    throw new Error(`Source Slave project folder is missing: ${missing.join(', ')}`);
  }

  const configText = fs.readFileSync(path.join(sourcePath, 'slave_config.h'), 'utf8');
  const missingTokens = REQUIRED_CONFIG_TOKENS.filter((token) => !configText.includes(token));
  if (missingTokens.length > 0) {
    throw new Error(`Source slave_config.h is not generator-ready. Missing: ${missingTokens.join(', ')}`);
  }
}

function folderNameForSlave(slaveId, slaveName) {
  return `CanBusSlave_ID_${slaveId}_${sanitizeForFilesystem(slaveName)}`;
}

function pathContains(parentPath, childPath) {
  const relative = path.relative(path.resolve(parentPath), path.resolve(childPath));
  return relative !== '' && !relative.startsWith('..') && !path.isAbsolute(relative);
}

function validateDestination(sourcePath, destinationPath) {
  const source = path.resolve(sourcePath);
  const destination = path.resolve(destinationPath);

  if (source === destination) {
    throw new Error('Destination folder cannot be the source Slave project folder.');
  }
  if (pathContains(destination, source)) {
    throw new Error('Destination folder cannot contain the source Slave project folder.');
  }
  if (pathContains(source, destination)) {
    throw new Error('Destination folder cannot be inside the source Slave project folder.');
  }
}

function uniqueDestinationPath(basePath) {
  if (!fs.existsSync(basePath)) return basePath;

  const dir = path.dirname(basePath);
  const name = path.basename(basePath);
  for (let n = 2; n < 1000; n++) {
    const candidate = path.join(dir, `${name}_${n}`);
    if (!fs.existsSync(candidate)) return candidate;
  }
  throw new Error('Could not find a unique destination folder name.');
}

function copyProject(sourcePath, destinationPath) {
  fs.cpSync(sourcePath, destinationPath, {
    recursive: true,
    filter: (src) => path.basename(src) !== '.DS_Store',
  });
}

function renameIno(projectPath) {
  const entries = fs.readdirSync(projectPath);
  const inoFiles = entries.filter((f) => f.toLowerCase().endsWith('.ino'));
  if (inoFiles.length !== 1) {
    throw new Error('Generated folder must contain exactly one Arduino .ino file.');
  }
  const sourceIno = path.join(projectPath, inoFiles[0]);
  const targetIno = path.join(projectPath, `${path.basename(projectPath)}.ino`);
  if (sourceIno !== targetIno) {
    fs.renameSync(sourceIno, targetIno);
  }
  return targetIno;
}

function writeGeneratedConfig(projectPath, slaveConfig) {
  const configPath = path.join(projectPath, 'slave_config.h');
  const text = fs.readFileSync(configPath, 'utf8');
  fs.writeFileSync(configPath, generateConfigHeader(text, slaveConfig), 'utf8');
}

// slaveConfig: { slaveId, slaveName, devices: [{ name, currentLimitA, defaultOn }] }
function generateSlaveProject(sourcePath, destinationPath, slaveConfig) {
  validateDestination(sourcePath, destinationPath);

  let created = false;
  try {
    copyProject(sourcePath, destinationPath);
    created = true;
    renameIno(destinationPath);
    writeGeneratedConfig(destinationPath, slaveConfig);
  } catch (err) {
    if (created && fs.existsSync(destinationPath)) {
      fs.rmSync(destinationPath, { recursive: true, force: true });
    }
    throw err;
  }

  return destinationPath;
}

module.exports = {
  REQUIRED_FILES,
  REQUIRED_CONFIG_TOKENS,
  validateSourceProject,
  folderNameForSlave,
  pathContains,
  validateDestination,
  uniqueDestinationPath,
  copyProject,
  renameIno,
  writeGeneratedConfig,
  generateSlaveProject,
};
