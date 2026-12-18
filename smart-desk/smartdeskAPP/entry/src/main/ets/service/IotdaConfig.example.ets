export interface IotdaConfig {
  IOTDA_HOST: string;
  PROJECT_ID: string;
  DEVICE_ID: string;
  IAM_ACCOUNT: string;
  IAM_PASSWORD: string;
  IAM_DOMAIN_NAME: string;
}

/*
 * Copy this file to IotdaConfig.ets and replace every placeholder with
 * credentials from your Huawei Cloud account. Do not commit IotdaConfig.ets.
 */
export const IOTDA_CONFIG: IotdaConfig = {
  IOTDA_HOST: 'https://YOUR_IOTDA_HOST',
  PROJECT_ID: 'YOUR_PROJECT_ID',
  DEVICE_ID: 'YOUR_DEVICE_ID',
  IAM_ACCOUNT: 'YOUR_IAM_ACCOUNT',
  IAM_PASSWORD: 'YOUR_IAM_PASSWORD',
  IAM_DOMAIN_NAME: 'YOUR_IAM_DOMAIN_NAME'
};
