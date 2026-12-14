// The part of WebUSB (https://wicg.github.io/webusb/) the device page uses: TypeScript's DOM types don't have it.
interface USBControlTransferParameters {
  requestType: "standard" | "class" | "vendor";
  recipient: "device" | "interface" | "endpoint" | "other";
  request: number;
  value: number;
  index: number;
}
interface USBInTransferResult { data?: DataView; status: "ok" | "stall" | "babble" }
interface USBOutTransferResult { bytesWritten: number; status: "ok" | "stall" }
interface USBConfiguration { configurationValue: number }
interface USBDevice {
  readonly vendorId: number;
  readonly productId: number;
  readonly productName?: string;
  readonly serialNumber?: string;
  readonly opened: boolean;
  readonly configuration: USBConfiguration | null;
  open(): Promise<void>;
  close(): Promise<void>;
  forget?(): Promise<void>;
  selectConfiguration(value: number): Promise<void>;
  controlTransferIn(setup: USBControlTransferParameters, length: number): Promise<USBInTransferResult>;
  controlTransferOut(setup: USBControlTransferParameters, data?: BufferSource): Promise<USBOutTransferResult>;
}
interface USBDeviceFilter { vendorId?: number; productId?: number }
interface USBConnectionEvent extends Event { readonly device: USBDevice }
interface USB extends EventTarget {
  getDevices(): Promise<USBDevice[]>;
  requestDevice(options: { filters: USBDeviceFilter[] }): Promise<USBDevice>;
}
interface Navigator { readonly usb?: USB }
