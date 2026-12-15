package main

import "time"

type DeviceState struct {
	DeviceID    string `gorm:"primaryKey;size:64"`
	BoxID       string `gorm:"size:64"`
	ItemUID     string `gorm:"size:64"`
	Temperature float64
	Status      string `gorm:"size:16"`
	Mode        string `gorm:"size:16"`

	Cooler   string   `gorm:"size:8"`

	SensorError bool `gorm:"not null;default:false"`
	Alarm       bool `gorm:"not null;default:false"`
	Muted       bool `gorm:"not null;default:false"`

	Setpoint *float64

	SafeMin float64 `gorm:"not null;default:17" json:"safe_min"`
	SafeMax float64 `gorm:"not null;default:19.5" json:"safe_max"`
	WarnMax float64 `gorm:"not null;default:20" json:"warn_max"`

	Fan1State   string `gorm:"size:16"`
	Fan1RPM     *int
	Fan1Fault   bool
	Fan1Percent int `gorm:"not null;default:0"`

	Fan2State   string `gorm:"size:16"`
	Fan2RPM     *int
	Fan2Fault   bool
	Fan2Percent int `gorm:"not null;default:0"`

	Online    bool
	LastSeen  time.Time
	UpdatedAt time.Time
}

type Reading struct {
	ID          uint   `gorm:"primaryKey"`
	DeviceID    string `gorm:"size:64;index:idx_dev_time,priority:1"`
	Temperature float64
	Status      string    `gorm:"size:16"`
	CreatedAt   time.Time `gorm:"index:idx_dev_time,priority:2"`
}

type Event struct {
	ID        uint      `gorm:"primaryKey"`
	DeviceID  string    `gorm:"size:64;index:idx_event_dev_time,priority:1"`
	Type      string    `gorm:"size:16"`
	Message   string    `gorm:"size:255"`
	CreatedAt time.Time `gorm:"index:idx_event_dev_time,priority:2"`
}

type Item struct {
	UID  string `gorm:"primaryKey;size:64" json:"uid"`
	Name string `gorm:"size:128" json:"name"`
}

type Box struct {
	UID       string    `gorm:"primaryKey;size:64" json:"uid"`
	Status    string    `gorm:"size:16;not null;default:available" json:"status"`
	ItemName  string    `gorm:"size:128" json:"item_name"`
	WeightKg  *float64  `json:"weight_kg"`
	CreatedAt time.Time `json:"created_at"`
	UpdatedAt time.Time `json:"updated_at"`
}

type Shipment struct {
	TransactionID string `gorm:"primaryKey;size:64" json:"transaction_id"`
	BoxUID        string `gorm:"uniqueIndex;size:64;not null" json:"box_uid"`

	DriverDistributorName string  `gorm:"size:128;not null" json:"driver_distributor_name"`
	ItemName              string  `gorm:"size:128;not null" json:"item_name"`
	WeightKg              float64 `gorm:"not null" json:"weight_kg"`

	CreatedAt time.Time  `json:"created_at"`
	UpdatedAt time.Time  `json:"updated_at"`
	EditCount uint8      `gorm:"not null;default:0" json:"edit_count"`
	EditedAt  *time.Time `json:"edited_at"`
}
